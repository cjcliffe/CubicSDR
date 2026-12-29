// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "CubicSDRDefs.h"
#include "SpectrumDsp.h"

#include "CubicSDR.h"
#include "SigMFDevice.h"
#include "ui/imgui/KeyEvent.h"
#include "Frequency.h"
#include "FileUtil.h"
#include "StringUtil.h"
#include "TuneRange.h"

#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>
#include <shellapi.h>
#endif

#ifdef USE_HAMLIB
#include "RigThread.h"
#endif

namespace {

CubicSDR *g_app = nullptr;

} // namespace

CubicSDR &GetCubicSDR() {
    return *g_app;
}

int main(int argc, char **argv) {
    CubicSDR app;
    g_app = &app;
    if (!app.init(argc, argv)) {
        return 1;
    }
    int rc = app.run();
    app.shutdown();
    return rc;
}

#ifdef _WIN32
int WINAPI WinMain(HINSTANCE /*instance*/, HINSTANCE /*prevInstance*/, LPSTR cmdLine, int /*cmdShow*/) {
    int argc = 0;
    LPWSTR *argvW = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::string> args;
    std::vector<char *> argv;
    if (argvW != nullptr) {
        for (int i = 0; i < argc; i++) {
            int bytes = WideCharToMultiByte(CP_UTF8, 0, argvW[i], -1, nullptr, 0, nullptr, nullptr);
            std::string arg((size_t)(bytes > 1 ? bytes - 1 : 0), '\0');
            if (bytes > 1) {
                WideCharToMultiByte(CP_UTF8, 0, argvW[i], -1, &arg[0], bytes, nullptr, nullptr);
            }
            args.push_back(arg);
        }
        LocalFree(argvW);
    }
    if (args.empty()) {
        args.emplace_back("CubicSDR");
    }
    for (size_t i = 0; i < args.size(); i++) {
        argv.push_back(&args[i][0]);
    }
    argv.push_back(nullptr);
    (void)cmdLine;
    return main((int)args.size(), argv.data());
}
#endif

#include <fstream>
#include <clocale>

#include "ui/imgui/DialogState.h"

#include <memory>


//#ifdef ENABLE_DIGITAL_LAB
//// console output buffer for windows
//#ifdef _WINDOWS
//class outbuf : public std::streambuf {
//	public:
//	outbuf() {
//		setp(0, 0);
//	}
//	virtual int_type overflow(int_type c = traits_type::eof()) {
//		return fputc(c, stdout) == EOF ? traits_type::eof() : c;
//	}
//};
//#endif
//#endif

#ifdef MINGW_PATCH
	FILE _iob[] = { *stdin, *stdout, *stderr };

	extern "C" FILE * __cdecl __iob_func(void)
	{
		return _iob;
	}

	extern "C" int __cdecl __isnan(double x)
	{
		return _finite(x)?0:1;
	}

	extern "C" int __cdecl __isnanf(float x)
	{
		return _finitef(x)?0:1;
	}
#endif


static void showBookmarkCatastophe() {
    openConfirm("Bookmark Last-Loaded Backup Failure :( :( :(",
        "All attempts to recover bookmarks have failed. \nWould you like to exit without touching any more save files?\nClick OK to exit without saving; or Cancel to continue anyways.",
        []() {
            GetCubicSDR().getAppFrame()->disableSave(true);
            GetCubicSDR().getAppFrame()->requestClose();
        });
}

static void showBookmarkBackupLoadFailed() {
    openConfirm("Bookmark Backup Load Failure :( :(",
        "Sorry; unable to load your bookmarks backup file. \nWould you like to attempt to load the last succssfully loaded bookmarks file?",
        []() {
            if (GetCubicSDR().getBookmarkMgr().hasLastLoad("bookmarks.xml")) {
                if (GetCubicSDR().getBookmarkMgr().loadFromFile("bookmarks.xml.lastloaded", false)) {
                    GetCubicSDR().getBookmarkMgr().updateBookmarks();
                    GetCubicSDR().getBookmarkMgr().updateActiveList();
                } else {
                    showBookmarkCatastophe();
                }
            }
        });
}

static void showBookmarkLoadFailed() {
    openConfirm("Bookmark Load Failure :(",
        "Sorry; unable to load your bookmarks file. \nWould you like to attempt to load the backup file?",
        []() {
            bool loadOk = false;
            if (GetCubicSDR().getBookmarkMgr().hasBackup("bookmarks.xml")) {
                loadOk = GetCubicSDR().getBookmarkMgr().loadFromFile("bookmarks.xml.backup", false);
            }
            if (loadOk) {
                GetCubicSDR().getBookmarkMgr().updateBookmarks();
                GetCubicSDR().getBookmarkMgr().updateActiveList();
            } else if (GetCubicSDR().getBookmarkMgr().hasLastLoad("bookmarks.xml")) {
                showBookmarkBackupLoadFailed();
            } else {
                showBookmarkCatastophe();
            }
        });
}


CubicSDR::CubicSDR() : coreState(DEFAULT_SAMPLE_RATE), agcMode(false)
{
    SetAppServices(this);

        config.load();

        sampleRateInitialized.store(false);
        agcMode.store(true);
        soloMode.store(false);
        shuttingDown.store(false);
        fdlgTarget = FDIALOG_TARGET_DEFAULT;
        stoppedDev = nullptr;
}

void CubicSDR::initAudioDevices() const {
    std::vector<RtAudio::DeviceInfo> devices;
    std::map<int, RtAudio::DeviceInfo> inputDevices, outputDevices;

    AudioThread::enumerateDevices(devices);

    for (auto & device : devices) {
        if (device.inputChannels) {
            inputDevices[(int)device.ID] = device;
        }
        if (device.outputChannels) {
            outputDevices[(int)device.ID] = device;
        }
    }

    GetCubicSDR().getDemodMgr().setOutputDevices(outputDevices);
}

bool CubicSDR::init(int argc, char **argv) {
    if (!parseArgs(argc, argv)) {
        return false;
    }

    //use the current locale most appropriate to this system,
    //so that character-related functions are likely to handle Unicode
    //better (by default, was "C" locale).
    std::setlocale(LC_ALL, "");

#ifdef _WIN32
    // The default Windows timer quantum (~15.6ms) beats against the frame
    // pacing and waterfall line pacing; request 1ms granularity instead.
    timeBeginPeriod(1);
    // Sample-critical workloads (multi-channel SDR feeding decoders while the
    // user works in other apps) keep their CPU share against normal-priority
    // processes; light use barely registers, so this costs other apps nothing
    // when idle.
    SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
#endif

    SDL_SetAppMetadata(CUBICSDR_TITLE, CUBICSDR_VERSION, nullptr);
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::cerr << "SDL init failed: " << SDL_GetError() << std::endl;
        return false;
    }

#ifdef USE_HAMLIB
    RigThread::enumerate();
#endif

    Modem::addModemFactory(ModemFM::factory, "FM", 200000);
    Modem::addModemFactory(ModemNBFM::factory, "NBFM", 12500);
    Modem::addModemFactory(ModemFMStereo::factory, "FMS", 200000);
    Modem::addModemFactory(ModemAM::factory, "AM", 6000);
    Modem::addModemFactory(ModemCW::factory, "CW", 500);
    Modem::addModemFactory(ModemLSB::factory, "LSB", 5400);
    Modem::addModemFactory(ModemUSB::factory, "USB", 5400);
    Modem::addModemFactory(ModemDSB::factory, "DSB", 5400);
    Modem::addModemFactory(ModemIQ::factory, "I/Q", 48000);
    Modem::addModemFactory(ModemFT8::factory, "FT8", 12000);

#ifdef ENABLE_DIGITAL_LAB
    Modem::addModemFactory(ModemAPSK::factory, "APSK", 200000);
    Modem::addModemFactory(ModemASK::factory, "ASK", 200000);
    Modem::addModemFactory(ModemBPSK::factory, "BPSK", 200000);
    Modem::addModemFactory(ModemDPSK::factory, "DPSK", 200000);
    Modem::addModemFactory(ModemFSK::factory, "FSK", 19200);
    Modem::addModemFactory(ModemGMSK::factory, "GMSK", 19200);
    Modem::addModemFactory(ModemOOK::factory, "OOK", 200000);
    Modem::addModemFactory(ModemPSK::factory, "PSK", 200000);
    Modem::addModemFactory(ModemQAM::factory, "QAM", 200000);
    Modem::addModemFactory(ModemQPSK::factory, "QPSK", 200000);
    Modem::addModemFactory(ModemSQAM::factory, "SQAM", 200000);
    Modem::addModemFactory(ModemST::factory, "ST", 200000);
#endif
    
    coreState.setFrequency(GetCubicSDR().getConfig()->getCenterFreq());
    coreState.setOffset(0);
    coreState.setPPM(0);
    devicesReady.store(false);
    devicesFailed.store(false);
    deviceSelectorOpen.store(false);

    initAudioDevices();

    // Visual Data
    spectrumVisualThread = std::make_unique<SpectrumVisualDataThread>();
    
    pipeIQVisualData = std::make_shared<DemodulatorThreadInputQueue>();
    pipeIQVisualData->set_max_num_items(1);
    
    pipeWaterfallIQVisualData = std::make_shared<DemodulatorThreadInputQueue>();
    pipeWaterfallIQVisualData->set_max_num_items(128);
    
    getSpectrumProcessor()->setInput(pipeIQVisualData);
    getSpectrumProcessor()->setHideDC(true);
    
    // I/Q Data
    pipeSDRIQData = std::make_shared<SDRThreadIQDataQueue>();
    pipeSDRIQData->set_max_num_items(100);

    pipePacedIQData = std::make_shared<SDRThreadIQDataQueue>();
    pipePacedIQData->set_max_num_items(4);

    sdrThread = std::make_unique<SDRThread>();
    sdrThread->setOutputQueue("IQDataOutput",pipeSDRIQData);

    sdrPacerThread = std::make_unique<SDRPacerThread>();
    sdrPacerThread->setInputQueue("IQDataInput", pipeSDRIQData);
    sdrPacerThread->setOutputQueue("IQDataOutput", pipePacedIQData);

    sdrPostThread = std::make_unique<SDRPostThread>();
    sdrPostThread->setInputQueue("IQDataInput", pipePacedIQData);

    sdrPostThread->setOutputQueue("IQVisualDataOutput", pipeIQVisualData);
    sdrPostThread->setOutputQueue("IQDataOutput", pipeWaterfallIQVisualData);
     
#if CUBICSDR_ENABLE_VIEW_SCOPE
    pipeAudioVisualData = std::make_shared<DemodulatorThreadOutputQueue>();
    pipeAudioVisualData->set_max_num_items(1);
    
    scopeProcessor.setInput(pipeAudioVisualData);
#else
    pipeAudioVisualData = nullptr;
#endif
    
#if CUBICSDR_ENABLE_VIEW_DEMOD
    demodVisualThread = std::make_unique<SpectrumVisualDataThread>();
    pipeDemodIQVisualData = std::make_shared<DemodulatorThreadInputQueue>();
    pipeDemodIQVisualData->set_max_num_items(1);
    
    if (getDemodSpectrumProcessor()) {
        getDemodSpectrumProcessor()->setInput(pipeDemodIQVisualData);
    }
    sdrPostThread->setOutputQueue("IQActiveDemodVisualDataOutput", pipeDemodIQVisualData);
#else
    pipeDemodIQVisualData = nullptr;
#endif

    // Now that input/output queue plumbing is completely done, we can
    //safely starts all the threads:
    t_SpectrumVisual =
        std::make_unique<std::thread>(&SpectrumVisualDataThread::threadMain, spectrumVisualThread.get());

    if (demodVisualThread != nullptr) {
        t_DemodVisual = std::make_unique<std::thread>(
            &SpectrumVisualDataThread::threadMain, demodVisualThread.get());
    }

    t_PacerSDR = std::make_unique<std::thread>(&SDRPacerThread::threadMain, sdrPacerThread.get());

    //Start SDRPostThread last.
    t_PostSDR = std::make_unique<std::thread>(&SDRPostThread::threadMain, sdrPostThread.get());
    

    sdrEnum = std::make_unique<SDREnumerator>();

    SDREnumerator::setManuals(config.getManualDevices());

    appframe = new AppFrame();
    if (appframe->getWindow() == nullptr) {
        return false;
    }
    startEnumThread();

//#ifdef __APPLE__
//    int main_policy;
//    struct sched_param main_param;
//
//    main_policy = SCHED_RR;
//    main_param.sched_priority = sched_get_priority_min(SCHED_RR)+2;
//
//    pthread_setschedparam(pthread_self(), main_policy, &main_param);
//#endif

    if (!GetCubicSDR().getBookmarkMgr().loadFromFile("bookmarks.xml")) {
        if (GetCubicSDR().getBookmarkMgr().hasBackup("bookmarks.xml")) {
            showBookmarkLoadFailed();
        } else if (GetCubicSDR().getBookmarkMgr().hasLastLoad("bookmarks.xml")) {
            showBookmarkBackupLoadFailed();
        } else {
            showBookmarkCatastophe();
        }
    } else {
        getBookmarkMgr().updateActiveList();
        getBookmarkMgr().updateBookmarks();
    }
    
    return true;
}

void CubicSDR::shutdown() {
    shuttingDown.store(true);

#if USE_HAMLIB
    if (rigIsActive()) {
        std::cout << "Terminating Rig thread.."  << std::endl << std::flush;
        stopRig();
    }
#endif

    bool terminationSequenceOK = true;

    //The thread feeding them all should be terminated first, so: 
    std::cout << "Terminating SDR thread.." << std::endl << std::flush ;
    if (t_SDR) {
        sdrThread->terminate();
        terminationSequenceOK = terminationSequenceOK && sdrThread->isTerminated(3000);
    }

    //in case termination sequence goes wrong, kill App brutally now because it can get stuck.
    if (!terminationSequenceOK) {
        ::exit(11);
    }

    stopIQRecording();

    std::cout << "Terminating SDR pacer thread.." << std::endl << std::flush;
    sdrPacerThread->terminate();
    terminationSequenceOK = terminationSequenceOK && sdrPacerThread->isTerminated(3000);

    std::cout << "Terminating SDR post-processing thread.." << std::endl << std::flush;
    sdrPostThread->terminate();

    //Wait for termination for sdrPostThread second:: since it is doing
    //mostly blocking push() to the other threads, they must stay alive
    //so that sdrPostThread can complete a processing loop and die.
    terminationSequenceOK = terminationSequenceOK && sdrPostThread->isTerminated(3000);

    //in case termination sequence goes wrong, kill App brutally now because it can get stuck. 
    if (!terminationSequenceOK) {
        std::cout << "Cannot terminate application properly, calling exit() now." << std::endl << std::flush;
        ::exit(12);
    }

    std::cout << "Terminating All Demodulators.." << std::endl << std::flush;
    demodMgr.terminateAll();

    std::cout << "Terminating Visual Processor threads.." << std::endl << std::flush;
    spectrumVisualThread->terminate();
    if (demodVisualThread) {
        demodVisualThread->terminate();
    }
    
    //Wait nicely
    terminationSequenceOK = terminationSequenceOK &&  spectrumVisualThread->isTerminated(1000);

    if (demodVisualThread) {
        terminationSequenceOK = terminationSequenceOK && demodVisualThread->isTerminated(1000);
    }

    //in case termination sequence goes wrong, kill App brutally because it can get stuck. 
    if (!terminationSequenceOK) {
        std::cout << "Cannot terminate application properly, calling exit() now." << std::endl << std::flush;
        ::exit(13);
    }

    //Then join the thread themselves:
    if (t_SDR) {
        t_SDR->join();
    }

    t_PostSDR->join();

    t_PacerSDR->join();

    if (t_DemodVisual) {
        t_DemodVisual->join();
    }
    
    t_SpectrumVisual->join();

    if (t_SDREnum != nullptr) {
        t_SDREnum->join();
        t_SDREnum.reset();
    }
    sdrEnum.reset();

    //Now only we can delete:
    t_SDR.reset();
    sdrThread.reset();
    sdrPostThread.reset();
    t_PostSDR.reset();
    sdrPacerThread.reset();
    t_PacerSDR.reset();
    t_SpectrumVisual.reset();
    spectrumVisualThread.reset();
    t_DemodVisual.reset();
    demodVisualThread.reset();

    //
    AudioThread::deviceCleanup();

    std::cout << "Application termination complete." << std::endl << std::flush;

#ifdef _WIN32
    timeEndPeriod(1);
#endif

    delete appframe;
    appframe = nullptr;
    playbackDevice.reset();

    SDL_Quit();
}

bool CubicSDR::parseArgs(int argc, char **argv) {
    useLocalMod.store(true);
    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i] != nullptr ? argv[i] : "";
        if (arg == "-h" || arg == "--help") {
            std::cout << "Usage: " << (argv[0] != nullptr ? argv[0] : "CubicSDR") << " [options]\n"
                      << "  -c, --config <name>   Specify a named configuration to use, i.e. '-c ham'\n"
                      << "  -m, --modpath <path>  Load modules from supplied path, i.e. '-m ~/SoapyMods/'\n"
#ifdef BUNDLE_SOAPY_MODS
                      << "  -b, --bundled         Use bundled SoapySDR modules first instead of local.\n"
#endif
                      << std::flush;
            return false;
        }
        if ((arg == "-c" || arg == "--config") && i + 1 < argc) {
            config.setConfigName(argv[++i]);
        } else if ((arg == "-m" || arg == "--modpath") && i + 1 < argc) {
            modulePath = argv[++i];
        }
#ifdef BUNDLE_SOAPY_MODS
        else if (arg == "-b" || arg == "--bundled") {
            useLocalMod.store(false);
        }
#endif
    }
    return true;
}

void CubicSDR::closeDeviceSelector() {
    if (deviceSelectorOpen) {
        closeDeviceDialog();
    }
}

void CubicSDR::deviceSelector(bool dismissOnStart) {
    if (deviceSelectorOpen) {
        return;
    }
    deviceSelectorOpen.store(true);
    openDeviceDialog(dismissOnStart);
}

void CubicSDR::addRemote(const std::string& remoteAddr) {
    SDREnumerator::addRemote(remoteAddr);
    devicesReady.store(false);
    startEnumThread();
}

void CubicSDR::startEnumThread() {
    if (t_SDREnum != nullptr) {
        if (!sdrEnum->isTerminated()) {
            return;
        }
        t_SDREnum->join();
        t_SDREnum.reset();
    }
    t_SDREnum = std::make_unique<std::thread>(&SDREnumerator::threadMain, sdrEnum.get());
}

void CubicSDR::removeRemote(const std::string& remoteAddr) {
    SDREnumerator::removeRemote(remoteAddr);
}

void CubicSDR::sdrThreadNotify(SDRThread::SDRThreadState state, const std::string& message) {

    std::lock_guard < std::mutex > lock(notify_busy);

   
    if (state == SDRThread::SDR_THREAD_INITIALIZED) {
        appframe->initDeviceParams(getDevice());
    }
    if (state == SDRThread::SDR_THREAD_MESSAGE) {
        notifyMessage = message;
    }
    if (state == SDRThread::SDR_THREAD_FAILED) {
        notifyMessage = message;
    }
}


void CubicSDR::sdrEnumThreadNotify(SDREnumerator::SDREnumState state, std::string message) {
    std::lock_guard < std::mutex > lock(notify_busy);

    if (state == SDREnumerator::SDR_ENUM_MESSAGE) {
        notifyMessage = message;
    }
    if (state == SDREnumerator::SDR_ENUM_DEVICES_READY) {
        devs = SDREnumerator::enumerate_devices("", true);
        devicesReady.store(true);
    }
    if (state == SDREnumerator::SDR_ENUM_FAILED) {
        devicesFailed.store(true);
    }
}


void CubicSDR::setFrequency(long long freq) {
    long long rangeMin, rangeMax;
    if (sdrThread && sdrThread->getDeviceFrequencyRange(rangeMin, rangeMax)) {
        freq = clampDeviceTune(freq, coreState.getOffset(), rangeMin, rangeMax, coreState.getSampleRate());
    } else if (freq < coreState.getSampleRate() / 2) {
        freq = coreState.getSampleRate() / 2;
    }
    coreState.setFrequency(freq);
    sdrThread->setFrequency(freq);
    getSpectrumProcessor()->setPeakHold(getSpectrumProcessor()->getPeakHold());

    //make the peak hold act on the current dmod also, like a zoomed-in version.
    if (getDemodSpectrumProcessor()) {
        getDemodSpectrumProcessor()->setPeakHold(getSpectrumProcessor()->getPeakHold());
    }

    // Stale waterfall lines are the wrong frequency: drop the visual
    // backlog so the display tracks the knob instead of spooling history.
    if (appframe && appframe->getWaterfallDataThread()) {
        appframe->getWaterfallDataThread()->flushPipeline();
    }
}

long long CubicSDR::getOffset() {
    return coreState.getOffset();
}

void CubicSDR::setOffset(long long ofs) {
    coreState.setOffset(ofs);
    
    if (sdrThread && !sdrThread->isTerminated()) {
        sdrThread->setOffset(coreState.getOffset());
    }
}

void CubicSDR::setAntennaName(const std::string& name) {
    antennaName = name;

    // Always forward, even empty (driver default): the thread persists
    // every name but only pokes the driver for real selections, so
    // picking default clears the previously saved antenna.
    if (sdrThread) {
        sdrThread->setAntenna(antennaName);
    }
}

const std::string& CubicSDR::getAntennaName() {
    return antennaName;
}

void CubicSDR::setChannelizerType(SDRPostThreadChannelizerType chType) {
    if (sdrPostThread && !sdrPostThread->isTerminated()) {
        sdrPostThread->setChannelizerType(chType);
    }
}

void CubicSDR::setStreamPacing(bool enabled) {
    if (sdrPacerThread && !sdrPacerThread->isTerminated()) {
        sdrPacerThread->setPacingEnabled(enabled);
    }
}

SDRPostThreadChannelizerType CubicSDR::getChannelizerType() {

    if (sdrPostThread && !sdrPostThread->isTerminated()) {
        return sdrPostThread->getChannelizerType();
    }

    return SDRPostThreadChannelizerType::SDRPostPFBCH;
}

long long CubicSDR::getFrequency() {
    return coreState.getFrequency();
}


void CubicSDR::lockFrequency(long long freq) {
    frequency_locked.store(true);
    lock_freq.store(freq);
    
    if (sdrThread && !sdrThread->isTerminated()) {
        sdrThread->lockFrequency(freq);
    }
}

bool CubicSDR::isFrequencyLocked() {
    return frequency_locked.load();
}

void CubicSDR::unlockFrequency() {
    frequency_locked.store(false);
    if (sdrThread && !sdrThread->isTerminated()) {
        sdrThread->unlockFrequency();
    }
}

void CubicSDR::setSampleRate(long long rate_in) {
    coreState.setSampleRate(rate_in);

    if (sdrThread) {
        sdrThread->setSampleRate(coreState.getSampleRate());
    }

    setFrequency(coreState.getFrequency());

    int fftSize = effectiveSpectrumFFT(getConfig()->getSpectrumFFTSize(), rate_in);
    appframe->setMainWaterfallFFTSize(fftSize);
    bool hideDC = rate_in > CHANNELIZER_RATE_MAX;
    appframe->getWaterfallDataThread()->getProcessor()->setHideDC(hideDC);
    spectrumVisualThread->getProcessor()->setHideDC(hideDC);
}

void CubicSDR::stopDevice(bool store, int waitMsForTermination) {
    
    //First we must stop the threads
    sdrThread->terminate();
    sdrThread->isTerminated(waitMsForTermination);

    if (t_SDR) {
        t_SDR->join();
        t_SDR.reset();
    }
    stopIQRecording();

    // Discard unprocessed backlog so downstream stops with the device
    // instead of spooling stale frames.
    if (sdrPacerThread && !sdrPacerThread->isTerminated()) {
        sdrPacerThread->requestFlush();
    }
    // Same for rendered lines: at high line rates the FFT queue holds
    // up to a second of waterfall that would otherwise spool out.
    if (appframe && appframe->getWaterfallDataThread()) {
        appframe->getWaterfallDataThread()->flushPipeline();
    }
    
    //Only now we can nullify devices
    if (store) {
        stoppedDev = sdrThread->getDevice();
    }
    else {
        stoppedDev = nullptr;
    }

    sdrThread->setDevice(nullptr);
}

bool CubicSDR::isDeviceRunning() {
    return t_SDR != nullptr && !sdrThread->isTerminated();
}

bool CubicSDR::startIQRecording() {
    if (iqRecorder) {
        return true;
    }
    if (!isDeviceRunning()) {
        showMessage("I/Q Recording", "Start an SDR device before recording I/Q.");
        return false;
    }
    if (!config.verifyRecordingPath()) {
        return false;
    }
    iqRecorder = std::make_shared<IQRecorderThread>(config.getRecordingPath(), getDeviceName(),
        "CubicSDR " CUBICSDR_VERSION, config.getRecordingFileTimeLimit());
    t_IQRecorder = std::make_unique<std::thread>(&IQRecorderThread::threadMain, iqRecorder.get());
    sdrThread->setIQRecorder(iqRecorder);
    return true;
}

void CubicSDR::stopIQRecording() {
    if (!iqRecorder) {
        return;
    }
    sdrThread->setIQRecorder(nullptr);
    iqRecorder->terminate();
    t_IQRecorder->join();
    t_IQRecorder.reset();
    bool failed = iqRecorder->hasFailed();
    iqRecorder.reset();
    if (failed && !shuttingDown.load()) {
        showMessage("I/Q Recording",
            "The recording is incomplete because the file could not be written. Check the free space and the recording path.");
    }
}

std::shared_ptr<IQRecorderThread> CubicSDR::getIQRecorder() {
    return iqRecorder;
}

void CubicSDR::startIQPlayback(const std::string &path) {
    auto device = std::make_unique<SDRDeviceInfo>();
    device->setDriver(SIGMF_DRIVER);
    device->setName("I/Q Recording");
    device->setAvailable(true);
    SoapySDR::Kwargs args;
    args["driver"] = SIGMF_DRIVER;
    args["file"] = path;
    device->setDeviceArgs(args);
    try {
        device->getSoapyDevice();
    } catch (const std::exception &e) {
        showMessage("I/Q Playback", e.what());
        return;
    }

    if (getDevice() != nullptr) {
        stopDevice(false, 2000);
    }
    appframe->clearDeviceParams();
    playbackDevice = std::move(device);
    playbackName = path.substr(path.find_last_of("/\\") + 1);
    playbackFrequency = (long long)playbackDevice->getSoapyDevice()->getFrequency(SOAPY_SDR_RX, 0, "RF");

    setDeviceArgs(SoapySDR::Kwargs());
    setStreamArgs(SoapySDR::Kwargs());
    setDevice(playbackDevice.get(), 0);
    appframe->updateTitle();
}

void CubicSDR::stopIQPlayback() {
    if (!isPlayingIQ()) {
        return;
    }
    stopDevice(false, 2000);
    appframe->clearDeviceParams();
    playbackDevice.reset();
    appframe->updateTitle();
}

bool CubicSDR::isPlayingIQ() {
    return playbackDevice != nullptr && getDevice() == playbackDevice.get();
}

std::string CubicSDR::getIQPlaybackName() {
    return playbackName;
}

void CubicSDR::updateIQPlayback() {
    if (!isPlayingIQ()) {
        return;
    }
    long long frequency = (long long)playbackDevice->getSoapyDevice()->getFrequency(SOAPY_SDR_RX, 0, "RF");
    if (frequency > 0 && frequency != playbackFrequency) {
        playbackFrequency = frequency;
        sdrThread->refreshDeviceFrequencyRange();
        setFrequency(frequency + coreState.getOffset());
    }
}

void CubicSDR::reEnumerateDevices() {
    if (t_SDREnum != nullptr && !sdrEnum->isTerminated()) {
        return;
    }
    devicesReady.store(false);
    devs = nullptr;
    if (appframe != nullptr) {
        appframe->clearDeviceParams();
    }
    SDREnumerator::reset();
    startEnumThread();
}

void CubicSDR::setDevice(SDRDeviceInfo *dev, int waitMsForTermination) {

    sdrThread->terminate();
    sdrThread->isTerminated(waitMsForTermination);
    
    if (t_SDR) {
       t_SDR->join();
       t_SDR.reset();
    }
    stopIQRecording();
    
    if (sdrPacerThread && !sdrPacerThread->isTerminated()) {
        sdrPacerThread->requestFlush();
    }
    // Same for rendered lines: the FFT queue holds old-device waterfall
    // that would otherwise spool out after the switch.
    if (appframe && appframe->getWaterfallDataThread()) {
        appframe->getWaterfallDataThread()->flushPipeline();
    }

    for (SoapySDR::Kwargs::const_iterator i = settingArgs.begin(); i != settingArgs.end(); i++) {
        sdrThread->writeSetting(i->first, i->second);
    }
    sdrThread->setStreamArgs(streamArgs);
    sdrThread->setDevice(dev);
    // The next launch should offer the radio again, not the recording.
    if (dev != playbackDevice.get()) {
        config.setLastDeviceId(dev->getDeviceId());
    }
    
    DeviceConfig *devConfig = config.getDevice(dev->getDeviceId());
    
    SoapySDR::Device *soapyDev = dev->getSoapyDevice();
    
    if (soapyDev) {
        if (long devSampleRate = devConfig->getSampleRate()) {
            coreState.setSampleRate(dev->getSampleRateNear(SOAPY_SDR_RX, 0, devSampleRate));
            sampleRateInitialized.store(true);
        }
        
        if (!sampleRateInitialized.load()) {
            coreState.setSampleRate(dev->getSampleRateNear(SOAPY_SDR_RX, 0, DEFAULT_SAMPLE_RATE));
            sampleRateInitialized.store(true);
        } else {
            coreState.setSampleRate(dev->getSampleRateNear(SOAPY_SDR_RX, 0, coreState.getSampleRate()));
        }

        setFrequency(coreState.getFrequency());
        setSampleRate(coreState.getSampleRate());

        setPPM(devConfig->getPPM());
        setOffset(devConfig->getOffset());
        setAGCMode(devConfig->getAGCMode());
        setAntennaName(devConfig->getAntennaName());

        t_SDR = std::make_unique<std::thread>(&SDRThread::threadMain, sdrThread.get());
}
    
    stoppedDev = nullptr;
}

SDRDeviceInfo *CubicSDR::getDevice() {
    if (!sdrThread->getDevice() && stoppedDev) {
        return stoppedDev;
    }

    return sdrThread->getDevice();
}

std::string CubicSDR::getDeviceName() {
    SDRDeviceInfo *dev = getDevice();
    if (dev == nullptr) {
        return "";
    }
    return config.getDevice(dev->getDeviceId())->getDeviceName();
}

ScopeVisualProcessor *CubicSDR::getScopeProcessor() {
    return &scopeProcessor;
}

SpectrumVisualProcessor *CubicSDR::getSpectrumProcessor() {
    return spectrumVisualThread->getProcessor();
}

SpectrumVisualProcessor *CubicSDR::getDemodSpectrumProcessor() {
    if (demodVisualThread) {
        return demodVisualThread->getProcessor();
    } else {
        return nullptr;
    }
}

DemodulatorThreadOutputQueuePtr CubicSDR::getAudioVisualQueue() {
    return pipeAudioVisualData;
}

DemodulatorThreadInputQueuePtr CubicSDR::getIQVisualQueue() {
    return pipeIQVisualData;
}

DemodulatorThreadInputQueuePtr CubicSDR::getWaterfallVisualQueue() {
    return pipeWaterfallIQVisualData;
}

BookmarkMgr &CubicSDR::getBookmarkMgr() {
    return bookmarkMgr;
}

DemodulatorMgr &CubicSDR::getDemodMgr() {
    return demodMgr;
}

SessionMgr &CubicSDR::getSessionMgr() {
    return sessionMgr;
}

SDRPostThread *CubicSDR::getSDRPostThread() {
    return sdrPostThread.get();
}

SDRThread *CubicSDR::getSDRThread() {
    return sdrThread.get();
}


void CubicSDR::notifyDemodulatorsChanged() {
    
    sdrPostThread->notifyDemodulatorsChanged();
}

long long CubicSDR::getSampleRate() {
    return coreState.getSampleRate();
}

void CubicSDR::removeDemodulator(const DemodulatorInstancePtr& demod) {
    if (!demod) {
        return;
    }
    demod->setActive(false);
    sdrPostThread->notifyDemodulatorsChanged();
    GetCubicSDR().getAppFrame()->notifyUpdateModemProperties();
}

std::vector<SDRDeviceInfo*>* CubicSDR::getDevices() {
    return devs;
}


AppConfig *CubicSDR::getConfig() {
    return &config;
}

void CubicSDR::setPPM(int ppm_in) {
    coreState.setPPM(ppm_in);
    if (sdrThread && !sdrThread->isTerminated()) {
        sdrThread->setPPM(coreState.getPPM());
    }
}

int CubicSDR::getPPM() {
    SDRDeviceInfo *dev = sdrThread->getDevice();
    if (dev) {
        coreState.setPPM(config.getDevice(dev->getDeviceId())->getPPM());
    }
    return coreState.getPPM();
}

void CubicSDR::showFrequencyInput(FrequencyDialogTarget targetMode, DemodulatorInstancePtr demod) {
    const std::string demodTitle("Set Demodulator Frequency (MHz default)");
    const std::string freqTitle("Set Center Frequency (MHz default)");
    const std::string bwTitle("Modem Bandwidth (150Hz - 500kHz, kHz default)");
    const std::string lpsTitle("Lines-Per-Second (1-1024)");
    const std::string avgTitle("Average Rate (0.1 - 0.99)");
    const std::string gainTitle("Gain Entry: " + GetCubicSDR().getActiveGainEntry());

    std::string title;
    auto activeModem = demod ? demod : demodMgr.getCurrentModem();

    if (targetMode == FDIALOG_TARGET_CENTERFREQ) {
        activeModem = nullptr;
    }

    switch (targetMode) {
        case FDIALOG_TARGET_DEFAULT:
        case FDIALOG_TARGET_FREQ:
            title = activeModem ?demodTitle:freqTitle;
            break;
        case FDIALOG_TARGET_CENTERFREQ:
            title = freqTitle;
            break;
        case FDIALOG_TARGET_BANDWIDTH:
            title = bwTitle;
            break;
        case FDIALOG_TARGET_WATERFALL_LPS:
            title = lpsTitle;
            break;
        case FDIALOG_TARGET_SPECTRUM_AVG:
            title = avgTitle;
            break;
        case FDIALOG_TARGET_GAIN:
            title = gainTitle;
            if (GetCubicSDR().getActiveGainEntry().empty()) {
                return;
            }
            break;
        default:
            break;
    }

    std::string initial;
    if (targetMode == FDIALOG_TARGET_DEFAULT || targetMode == FDIALOG_TARGET_FREQ
        || targetMode == FDIALOG_TARGET_CENTERFREQ) {
        if (activeModem) {
            initial = frequencyToStr(activeModem->getFrequency());
        } else {
            initial = frequencyToStr(GetCubicSDR().getFrequency());
        }
    }

    if (targetMode == FDIALOG_TARGET_BANDWIDTH) {
        std::string lastDemodType = activeModem ? activeModem->getDemodulatorType()
                                               : GetCubicSDR().getDemodMgr().getLastDemodulatorType();
        if (lastDemodType == "USB" || lastDemodType == "LSB") {
            initial = frequencyToStr(GetCubicSDR().getDemodMgr().getLastBandwidth() / 2);
        } else {
            initial = frequencyToStr(GetCubicSDR().getDemodMgr().getLastBandwidth());
        }
    }

    if (targetMode == FDIALOG_TARGET_WATERFALL_LPS) {
        initial = std::to_string(GetCubicSDR().getAppFrame()->getWaterfallDataThread()->getLinesPerSecond());
    }

    if (targetMode == FDIALOG_TARGET_SPECTRUM_AVG) {
        initial = std::to_string(GetCubicSDR().getSpectrumProcessor()->getFFTAverageRate());
    }

    if (targetMode == FDIALOG_TARGET_GAIN) {
        if (!GetCubicSDR().getActiveGainEntry().empty()) {
            initial = std::to_string((int)GetCubicSDR().getGain(GetCubicSDR().getActiveGainEntry()));
        }
    }

    openDialog(targetMode, false, activeModem, title, initial);
}

void CubicSDR::showLabelInput(DemodulatorInstancePtr demod) {

    DemodulatorInstancePtr selectedDemod = demod;

    if (selectedDemod != nullptr) {
        const std::string demodTitle("Edit Demodulator label");

        std::string labelStr = wstringToUtf8(selectedDemod->getDemodulatorUserLabel());
        if (labelStr.empty()) {
            labelStr = selectedDemod->getDemodulatorType();
        }

        openDialog(FDIALOG_TARGET_DEFAULT, true, selectedDemod, demodTitle, labelStr);
    }
}

AppFrame *CubicSDR::getAppFrame() {
    return appframe;
}

void CubicSDR::setFrequencySnap(int snap_in) {
    coreState.setFrequencySnap(snap_in);
}

int CubicSDR::getFrequencySnap() {
    return coreState.getFrequencySnap();
}

bool CubicSDR::areDevicesReady() {
    return devicesReady.load();
}

void CubicSDR::notifyMainUIOfDeviceChange(bool forceRefreshOfGains) {
    appframe->notifyDeviceChanged();

	if (forceRefreshOfGains) {
		appframe->refreshGainUI();
	}
}

std::string CubicSDR::getExecutableDir() {
    std::string dir;
    const char *base = SDL_GetBasePath();
    if (base != nullptr) {
        dir = base;
        while (dir.size() > 1 && (dir.back() == '/' || dir.back() == '\\')) {
            dir.pop_back();
        }
    }
#ifdef __APPLE__
    const std::string resources = "/Resources";
    if (dir.size() > resources.size()
        && dir.compare(dir.size() - resources.size(), resources.size(), resources) == 0) {
        dir.replace(dir.size() - resources.size(), resources.size(), "/MacOS");
    }
#endif
    return dir;
}

bool CubicSDR::getMainViewWindow(long long &centerHz, long long &spanHz) {
    if (appframe && appframe->getWaterfallCanvas()) {
        centerHz = appframe->getWaterfallCanvas()->getCenterFrequency();
        spanHz = appframe->getWaterfallCanvas()->getBandwidth();
        return true;
    }
    return false;
}

bool CubicSDR::isUserDemodBusy() {
    return getAppFrame()->isUserDemodBusy();
}

void CubicSDR::notifyUpdateModemProperties() {
    getAppFrame()->notifyUpdateModemProperties();
}

std::string CubicSDR::getUserDataDir() {
#ifdef _WIN32
    char *appData = nullptr;
    size_t len = 0;
    _dupenv_s(&appData, &len, "APPDATA");
    std::string dir = appData != nullptr ? appData : "";
    if (appData != nullptr) {
        free(appData);
    }
    dir += filePathSeparator;
    dir += CUBICSDR_INSTALL_NAME;
    return dir;
#else
    const char *home = getenv("HOME");
    std::string dir = home != nullptr ? home : "";
#ifdef __APPLE__
    dir += "/Library/Application Support/";
    dir += CUBICSDR_INSTALL_NAME;
    return dir;
#else
    std::string lower = dir + "/.cubicsdr";
    std::string exact = dir + "/." + CUBICSDR_INSTALL_NAME;
    if (FileUtil::dirExists(lower) || !FileUtil::dirExists(exact)) {
        return lower;
    }
    return exact;
#endif
#endif
}

void CubicSDR::showMessage(const std::string &title, const std::string &message) {
    SDL_Window *parent = appframe != nullptr ? appframe->getWindow() : nullptr;
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, title.c_str(), message.c_str(), parent);
}

std::string CubicSDR::getClipboardText() {
    std::string text;
    const char *clip = SDL_GetClipboardText();
    if (clip != nullptr) {
        text = clip;
        SDL_free((void *)clip);
    }
    return text;
}

void CubicSDR::setClipboardText(const std::string &text) {
    SDL_SetClipboardText(text.c_str());
}

bool CubicSDR::getBookmarkBranchExpandState(const std::string &branch) {
    return getAppFrame()->getBookmarkView()->getExpandState(branch);
}

void CubicSDR::setBookmarkBranchExpandState(const std::string &branch, bool expanded) {
    getAppFrame()->getBookmarkView()->setExpandState(branch, expanded);
}

void CubicSDR::refreshBookmarkActiveList() {
    if (isShuttingDown()) {
        return;
    }

    BookmarkCanvas *bmv = getAppFrame()->getBookmarkView();

    if (bmv) {
        bmv->updateActiveList();
    }
}

void CubicSDR::refreshBookmarkActiveLabels() {
    if (isShuttingDown()) {
        return;
    }

    BookmarkCanvas *bmv = getAppFrame()->getBookmarkView();

    if (bmv) {
        bmv->updateActiveLabels();
    }
}

void CubicSDR::refreshBookmarks() {
    BookmarkCanvas *bmv = getAppFrame()->getBookmarkView();

    if (bmv) {
        bmv->updateBookmarks();
    }
}

void CubicSDR::refreshBookmarks(const std::string &group) {
    BookmarkCanvas *bmv = getAppFrame()->getBookmarkView();

    if (bmv) {
        bmv->updateBookmarks(group);
    }
}

bool CubicSDR::getMainZoomedView(long long &centerFreq, long long &bandwidth) {
    WaterfallCanvas *waterfallCanvas = getAppFrame()->getWaterfallCanvas();

    if (waterfallCanvas->getViewState()) {
        centerFreq = waterfallCanvas->getCenterFrequency();
        bandwidth = waterfallCanvas->getBandwidth();
        return true;
    }

    return false;
}

void CubicSDR::setMainZoomedView(long long centerFreq, long long bandwidth) {
    getAppFrame()->getSpectrumCanvas()->setView(centerFreq, bandwidth);
    getAppFrame()->getWaterfallCanvas()->setView(centerFreq, bandwidth);
}

void CubicSDR::resetMainZoomedView() {
    getAppFrame()->getSpectrumCanvas()->disableView();
    getAppFrame()->getWaterfallCanvas()->disableView();
    getAppFrame()->getSpectrumCanvas()->setCenterFrequency(getFrequency());
    getAppFrame()->getWaterfallCanvas()->setCenterFrequency(getFrequency());
}

bool CubicSDR::areDevicesEnumerating() {
    return !sdrEnum->isTerminated();
}

bool CubicSDR::areModulesMissing() {
    return devicesFailed.load();
}

std::string CubicSDR::getNotification() {
    std::string msg;
    std::lock_guard < std::mutex > lock(notify_busy);
    msg = notifyMessage;
   
    return msg;
}

void CubicSDR::setDeviceSelectorClosed() {
    deviceSelectorOpen.store(false);
}

bool CubicSDR::isDeviceSelectorOpen() {
	return deviceSelectorOpen.load();
}

void CubicSDR::setAGCMode(bool mode) {
    agcMode.store(mode);

    if (sdrThread && !sdrThread->isTerminated()) {
        sdrThread->setAGCMode(mode);
    }
}

bool CubicSDR::getAGCMode() {
    return agcMode.load();
}


void CubicSDR::setGain(const std::string& name, float gain_in) {
    sdrThread->setGain(name,gain_in);
}

float CubicSDR::getGain(const std::string& name) {
    return sdrThread->getGain(name);
}

void CubicSDR::setStreamArgs(SoapySDR::Kwargs streamArgs_in) {
    streamArgs = streamArgs_in;
}

void CubicSDR::setDeviceArgs(SoapySDR::Kwargs settingArgs_in) {
    settingArgs = settingArgs_in;
}

bool CubicSDR::getUseLocalMod() {
    return useLocalMod.load();
}

std::string CubicSDR::getModulePath() {
    return modulePath;
}

void CubicSDR::setActiveGainEntry(std::string gainName) {
    activeGain = gainName;
}

std::string CubicSDR::getActiveGainEntry() {
    return activeGain;
}

void CubicSDR::setSoloMode(bool solo) {
    soloMode.store(solo);
}

bool CubicSDR::getSoloMode() {
    return soloMode.load();
}

bool CubicSDR::isShuttingDown()
{
    return shuttingDown.load();
}

namespace {

int sdlTranslateKey(SDL_Keycode code) {
    if (code >= SDLK_0 && code <= SDLK_9) {
        return (int)code;
    }
    if (code >= SDLK_A && code <= SDLK_Z) {
        return (int)code - ('a' - 'A');
    }
    // SDL scancode-derived codes are not one F1-F24 run: navigation and
    // the numpad sit between F12 and F13, and KP_0 sorts after KP_9.
    if (code >= SDLK_F1 && code <= SDLK_F12) {
        return SHELL_KEY_F1 + (int)(code - SDLK_F1);
    }
    if (code >= SDLK_F13 && code <= SDLK_F24) {
        return SHELL_KEY_F13 + (int)(code - SDLK_F13);
    }
    switch (code) {
    case SDLK_BACKSPACE:
        return SHELL_KEY_BACK;
    case SDLK_TAB:
        return SHELL_KEY_TAB;
    case SDLK_RETURN:
        return SHELL_KEY_RETURN;
    case SDLK_ESCAPE:
        return SHELL_KEY_ESCAPE;
    case SDLK_SPACE:
        return SHELL_KEY_SPACE;
    case SDLK_DELETE:
        return SHELL_KEY_DELETE;
    case SDLK_INSERT:
        return SHELL_KEY_INSERT;
    case SDLK_HOME:
        return SHELL_KEY_HOME;
    case SDLK_END:
        return SHELL_KEY_END;
    case SDLK_PAGEUP:
        return SHELL_KEY_PAGEUP;
    case SDLK_PAGEDOWN:
        return SHELL_KEY_PAGEDOWN;
    case SDLK_LEFT:
        return SHELL_KEY_LEFT;
    case SDLK_UP:
        return SHELL_KEY_UP;
    case SDLK_RIGHT:
        return SHELL_KEY_RIGHT;
    case SDLK_DOWN:
        return SHELL_KEY_DOWN;
    case SDLK_LSHIFT:
    case SDLK_RSHIFT:
        return SHELL_KEY_SHIFT;
    case SDLK_LCTRL:
    case SDLK_RCTRL:
        return SHELL_KEY_CONTROL;
    case SDLK_LALT:
    case SDLK_RALT:
        return SHELL_KEY_MENU;
    case SDLK_KP_ENTER:
        return SHELL_KEY_NUMPAD_ENTER;
    case SDLK_KP_0:
        return SHELL_KEY_NUMPAD0;
    case SDLK_KP_1:
        return SHELL_KEY_NUMPAD1;
    case SDLK_KP_2:
        return SHELL_KEY_NUMPAD2;
    case SDLK_KP_3:
        return SHELL_KEY_NUMPAD3;
    case SDLK_KP_4:
        return SHELL_KEY_NUMPAD4;
    case SDLK_KP_5:
        return SHELL_KEY_NUMPAD5;
    case SDLK_KP_6:
        return SHELL_KEY_NUMPAD6;
    case SDLK_KP_7:
        return SHELL_KEY_NUMPAD7;
    case SDLK_KP_8:
        return SHELL_KEY_NUMPAD8;
    case SDLK_KP_9:
        return SHELL_KEY_NUMPAD9;
    default:
        break;
    }
    if (code >= 32 && code < 127) {
        return (int)code;
    }
    return SHELL_KEY_NONE;
}

KeyEvent sdlTranslateKeyEvent(const SDL_KeyboardEvent &event) {
    KeyEvent key;
    key.code = sdlTranslateKey(event.key);
    key.shift = (event.mod & (SDL_KMOD_LSHIFT | SDL_KMOD_RSHIFT)) != 0;
    key.ctrl = (event.mod & (SDL_KMOD_LCTRL | SDL_KMOD_RCTRL)) != 0;
    key.alt = (event.mod & (SDL_KMOD_LALT | SDL_KMOD_RALT)) != 0;
    return key;
}

void sdlMouseMods(bool &shift, bool &alt) {
    SDL_Keymod mod = SDL_GetModState();
    shift = (mod & (SDL_KMOD_LSHIFT | SDL_KMOD_RSHIFT)) != 0;
    alt = (mod & (SDL_KMOD_LALT | SDL_KMOD_RALT)) != 0;
}

} // namespace

int CubicSDR::run() {
    bool running = true;
    bool shown = false;
    while (running) {
        uint64_t frameStartNs = SDL_GetTicksNS();
        pumpEvents(running);
        if (!running) {
            break;
        }
        if (!shown) {
            shown = true;
            SDL_Window *window = appframe->getWindow();
            SDL_ShowWindow(window);
            // A hidden window reports its restored size; the true (possibly
            // maximized) geometry only exists after showing, so sync here and
            // open the startup dialog now so it centers correctly.
            SDL_SyncWindow(window);
            int cw = 0;
            int ch = 0;
            SDL_GetWindowSize(window, &cw, &ch);
            appframe->getShell()->onResize(cw, ch);
            deviceSelector(true);
        }
        appframe->runFrame();
        uint64_t elapsedNs = SDL_GetTicksNS() - frameStartNs;
        uint64_t budgetNs = (uint64_t)appframe->getFrameIntervalMs() * 1000000ULL;
        if (elapsedNs < budgetNs) {
            SDL_DelayNS(budgetNs - elapsedNs);
        }
    }
    return 0;
}

void CubicSDR::pumpEvents(bool &running) {
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        switch (ev.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            appframe->requestClose();
            break;
        case SDL_EVENT_WINDOW_RESIZED:
            appframe->onWindowResized(ev.window.data1, ev.window.data2);
            break;
        case SDL_EVENT_WINDOW_MOVED:
            appframe->trackWindowGeometry();
            break;
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
            appframe->setActive(true);
            break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            appframe->setActive(false);
            appframe->getShell()->feedFocus(false);
            break;
        case SDL_EVENT_WINDOW_MOUSE_ENTER:
            appframe->getShell()->feedEnter();
            break;
        case SDL_EVENT_WINDOW_MOUSE_LEAVE:
            appframe->getShell()->feedLeave();
            break;
        case SDL_EVENT_MOUSE_MOTION: {
            bool shift = false;
            bool alt = false;
            sdlMouseMods(shift, alt);
            appframe->getShell()->feedMotion(ev.motion.x, ev.motion.y, shift, alt);
            break;
        }
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            bool shift = false;
            bool alt = false;
            sdlMouseMods(shift, alt);
            int button = 0;
            if (ev.button.button == SDL_BUTTON_RIGHT) {
                button = 1;
            } else if (ev.button.button == SDL_BUTTON_MIDDLE) {
                button = 2;
            }
            appframe->getShell()->feedButton(
                button, ev.button.clicks, ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN, ev.button.x,
                ev.button.y, shift, alt);
            break;
        }
        case SDL_EVENT_MOUSE_WHEEL: {
            bool shift = false;
            bool alt = false;
            sdlMouseMods(shift, alt);
            float mx = 0.0f;
            float my = 0.0f;
            SDL_GetMouseState(&mx, &my);
            float scrollX = ev.wheel.x;
            float scrollY = ev.wheel.y;
            if (ev.wheel.direction == SDL_MOUSEWHEEL_FLIPPED) {
                scrollX = -scrollX;
                scrollY = -scrollY;
            }
            appframe->getShell()->feedWheel(mx, my, scrollX, scrollY, shift, alt);
            break;
        }
        case SDL_EVENT_KEY_DOWN: {
            // Repeats flow through like first presses: stepped keys
            // (tuning, nudges) advance per press, and dialog fields
            // get held-key repeat; held-state keys just re-latch.
            KeyEvent key = sdlTranslateKeyEvent(ev.key);
            bool wasOpen = dialogState().open;
            appframe->OnGlobalKeyDown(key);
            if (!wasOpen && dialogState().open) {
                dialogState().suppressCharOnce = true;
            }
            break;
        }
        case SDL_EVENT_KEY_UP: {
            if (!ev.key.repeat) {
                KeyEvent key = sdlTranslateKeyEvent(ev.key);
                appframe->OnGlobalKeyUp(key);
            }
            break;
        }
        case SDL_EVENT_TEXT_INPUT:
            appframe->OnGlobalTextInput(ev.text.text);
            break;
        default:
            break;
        }
    }
    if (appframe->isCloseRequested()) {
        appframe->close();
        running = false;
    }
}

#ifdef USE_HAMLIB
RigThread *CubicSDR::getRigThread() {
    return rigThread.get();
}

void CubicSDR::initRig(int rigModel, std::string rigPort, int rigSerialRate) {
    if (rigThread) {

        rigThread->terminate();
        rigThread->isTerminated(1000);
    }

    if (t_Rig && t_Rig->joinable()) {
        t_Rig->join();
    }

    //now we can delete
    if (rigThread) {
        rigThread.reset();
    }
    if (t_Rig) {
        t_Rig.reset();
    }

    rigThread = std::make_unique<RigThread>();
    rigThread->initRig(rigModel, rigPort, rigSerialRate);
    rigThread->setControlMode(GetCubicSDR().getConfig()->getRigControlMode());
    rigThread->setFollowMode(GetCubicSDR().getConfig()->getRigFollowMode());
    rigThread->setCenterLock(GetCubicSDR().getConfig()->getRigCenterLock());
    rigThread->setFollowModem(GetCubicSDR().getConfig()->getRigFollowModem());

    t_Rig = std::make_unique<std::thread>(&RigThread::threadMain, rigThread.get());
}

void CubicSDR::stopRig() {
    if (!rigThread) {
        return;
    }
    
    if (rigThread) {
        rigThread->terminate();
        rigThread->isTerminated(1000);

        if (rigThread->getErrorState()) {
            if (shuttingDown.load()) {
                std::cerr << "Rig Control Error: " << rigThread->getErrorMessage() << std::endl;
            } else {
                openConfirm("Rig Control Error", rigThread->getErrorMessage(), nullptr);
            }
        }
    }

    if (t_Rig && t_Rig->joinable()) {
        t_Rig->join();   
    }

    //now we can delete
    if (rigThread) {
        rigThread.reset();
    }

    if (t_Rig) {
        t_Rig.reset();
    }
}

bool CubicSDR::rigIsActive() {
    return (rigThread && !rigThread->isTerminated());
}

#endif
