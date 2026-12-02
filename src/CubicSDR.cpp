// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#define OPENGL

#include "CubicSDRDefs.h"
#include "SpectrumDsp.h"
#include "wx/wxprec.h"

#ifndef WX_PRECOMP
#include "wx/wx.h"
#endif

#if !wxUSE_GLCANVAS
#error "OpenGL required: set wxUSE_GLCANVAS to 1 and rebuild the library"
#endif

#include "CubicSDR.h"
#include "ui/imgui/KeyEvent.h"
#include "Frequency.h"
#include <wx/stdpaths.h>
#include <wx/filename.h>
#include <wx/msgdlg.h>
#include <wx/clipbrd.h>
#include "TuneRange.h"

#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>
#endif

#ifdef _OSX_APP_
#include "CoreFoundation/CoreFoundation.h"
#endif

#ifdef USE_HAMLIB
#include "RigThread.h"
#endif

IMPLEMENT_APP(CubicSDR)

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
            wxGetApp().getAppFrame()->disableSave(true);
            wxGetApp().getAppFrame()->Close(false);
        });
}

static void showBookmarkBackupLoadFailed() {
    openConfirm("Bookmark Backup Load Failure :( :(",
        "Sorry; unable to load your bookmarks backup file. \nWould you like to attempt to load the last succssfully loaded bookmarks file?",
        []() {
            if (wxGetApp().getBookmarkMgr().hasLastLoad("bookmarks.xml")) {
                if (wxGetApp().getBookmarkMgr().loadFromFile("bookmarks.xml.lastloaded", false)) {
                    wxGetApp().getBookmarkMgr().updateBookmarks();
                    wxGetApp().getBookmarkMgr().updateActiveList();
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
            if (wxGetApp().getBookmarkMgr().hasBackup("bookmarks.xml")) {
                loadOk = wxGetApp().getBookmarkMgr().loadFromFile("bookmarks.xml.backup", false);
            }
            if (loadOk) {
                wxGetApp().getBookmarkMgr().updateBookmarks();
                wxGetApp().getBookmarkMgr().updateActiveList();
            } else if (wxGetApp().getBookmarkMgr().hasLastLoad("bookmarks.xml")) {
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

    wxGetApp().getDemodMgr().setOutputDevices(outputDevices);
}

bool CubicSDR::OnInit() {

    //use the current locale most appropriate to this system,
    //so that character-related functions are likely to handle Unicode
    //better (by default, was "C" locale).
    std::setlocale(LC_ALL, "");

#ifdef _WIN32
    // The default Windows timer quantum (~15.6ms) beats against the frame
    // timer and waterfall line pacing; request 1ms granularity instead.
    timeBeginPeriod(1);
    // Sample-critical workloads (multi-channel SDR feeding decoders while the
    // user works in other apps) keep their CPU share against normal-priority
    // processes; light use barely registers, so this costs other apps nothing
    // when idle.
    SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
#endif

//#ifdef _OSX_APP_
//    CFBundleRef mainBundle = CFBundleGetMainBundle();
//    CFURLRef resourcesURL = CFBundleCopyResourcesDirectoryURL(mainBundle);
//    char path[PATH_MAX];
//    if (!CFURLGetFileSystemRepresentation(resourcesURL, TRUE, (UInt8 *)path, PATH_MAX))
//    {
//        // error!
//    }
//    CFRelease(resourcesURL);
//    chdir(path);
//#endif

    if (!wxApp::OnInit()) {
        return false;
    }

    //Deactivated code to allocate an explicit Console on Windows.
    //This tends to hang the application on heavy demod (re)creation.
    //To continue to debug with std::cout traces, simply run CubicSDR in a MINSYS2 compatble shell on Windows:
    //ex: Cygwin shell, Git For Windows Bash shell....
#if (0)
    	if (AllocConsole()) {
    		freopen("CONOUT$", "w", stdout);
    		SetConsoleTextAttribute(GetStdHandle(STD_OUTPUT_HANDLE), FOREGROUND_GREEN | FOREGROUND_BLUE | FOREGROUND_RED);
            SetConsoleTitle(L"CubicSDR: stdout");
          
    	}

        //refresh
        ofstream ob;
        std::streambuf *sb = std::cout.rdbuf();
        std::cout.rdbuf(sb);
#endif
        
    
    wxApp::SetAppName(CUBICSDR_INSTALL_NAME);

#ifdef USE_HAMLIB
    t_Rig = nullptr;
    rigThread = nullptr;
    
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
    
    coreState.setFrequency(wxGetApp().getConfig()->getCenterFreq());
    coreState.setOffset(0);
    coreState.setPPM(0);
    devicesReady.store(false);
    devicesFailed.store(false);
    deviceSelectorOpen.store(false);

    initAudioDevices();

    // Visual Data
    spectrumVisualThread = new SpectrumVisualDataThread();
    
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

    sdrThread = new SDRThread();
    sdrThread->setOutputQueue("IQDataOutput",pipeSDRIQData);

    sdrPacerThread = new SDRPacerThread();
    sdrPacerThread->setInputQueue("IQDataInput", pipeSDRIQData);
    sdrPacerThread->setOutputQueue("IQDataOutput", pipePacedIQData);

    sdrPostThread = new SDRPostThread();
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
    demodVisualThread = new SpectrumVisualDataThread();
    pipeDemodIQVisualData = std::make_shared<DemodulatorThreadInputQueue>();
    pipeDemodIQVisualData->set_max_num_items(1);
    
    if (getDemodSpectrumProcessor()) {
        getDemodSpectrumProcessor()->setInput(pipeDemodIQVisualData);
    }
    sdrPostThread->setOutputQueue("IQActiveDemodVisualDataOutput", pipeDemodIQVisualData);
#else
    demodVisualThread = nullptr;
    pipeDemodIQVisualData = nullptr;
    t_DemodVisual = nullptr;
#endif

    // Now that input/output queue plumbing is completely done, we can
    //safely starts all the threads:
    t_SpectrumVisual = new std::thread(&SpectrumVisualDataThread::threadMain, spectrumVisualThread);

    if (demodVisualThread != nullptr) {
        t_DemodVisual = new std::thread(&SpectrumVisualDataThread::threadMain, demodVisualThread);
    }

    t_PacerSDR = new std::thread(&SDRPacerThread::threadMain, sdrPacerThread);

    //Start SDRPostThread last.
    t_PostSDR = new std::thread(&SDRPostThread::threadMain, sdrPostThread);
    

    sdrEnum = new SDREnumerator();
    
    SDREnumerator::setManuals(config.getManualDevices());

    appframe = new AppFrame();
	t_SDREnum = new std::thread(&SDREnumerator::threadMain, sdrEnum);

//#ifdef __APPLE__
//    int main_policy;
//    struct sched_param main_param;
//
//    main_policy = SCHED_RR;
//    main_param.sched_priority = sched_get_priority_min(SCHED_RR)+2;
//
//    pthread_setschedparam(pthread_self(), main_policy, &main_param);
//#endif

    if (!wxGetApp().getBookmarkMgr().loadFromFile("bookmarks.xml")) {
        if (wxGetApp().getBookmarkMgr().hasBackup("bookmarks.xml")) {
            showBookmarkLoadFailed();
        } else if (wxGetApp().getBookmarkMgr().hasLastLoad("bookmarks.xml")) {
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

int CubicSDR::OnExit() {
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
    sdrThread->terminate();
    terminationSequenceOK = terminationSequenceOK && sdrThread->isTerminated(3000);

    //in case termination sequence goes wrong, kill App brutally now because it can get stuck. 
    if (!terminationSequenceOK) {
        //no trace here because it could occur if the device is not started.  
        ::exit(11);
    }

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

    //Now only we can delete:
    delete t_SDR;
    t_SDR = nullptr;

    delete sdrThread;
    sdrThread = nullptr;

    delete sdrPostThread;
    sdrPostThread = nullptr;

    delete t_PostSDR;
    t_PostSDR = nullptr;

    delete sdrPacerThread;
    sdrPacerThread = nullptr;

    delete t_PacerSDR;
    t_PacerSDR = nullptr;

    delete t_SpectrumVisual;
    t_SpectrumVisual = nullptr;

    delete spectrumVisualThread;
    spectrumVisualThread = nullptr;

    delete t_DemodVisual;
    t_DemodVisual = nullptr;

    delete demodVisualThread;
    demodVisualThread = nullptr;

    //
    AudioThread::deviceCleanup();

    std::cout << "Application termination complete." << std::endl << std::flush;

#ifdef _WIN32
    timeEndPeriod(1);
#endif

    return wxApp::OnExit();
}

void CubicSDR::OnInitCmdLine(wxCmdLineParser& parser) {
    parser.SetDesc (commandLineInfo);
    parser.SetSwitchChars (wxT("-"));
}

bool CubicSDR::OnCmdLineParsed(wxCmdLineParser& parser) {
    auto *confName = new wxString;
    if (parser.Found("c",confName)) {
        if (!confName->empty()) {
            config.setConfigName(confName->ToStdString());
        }
    }

#ifdef BUNDLE_SOAPY_MODS
    if (parser.Found("b")) {
        useLocalMod.store(false);
    } else {
        useLocalMod.store(true);
    }
#else
    useLocalMod.store(true);
#endif

    auto *modPath = new wxString;

    if (parser.Found("m",modPath)) {
        if (!modPath->empty()) {
            modulePath = modPath->ToStdString();
        } else {
            modulePath = "";
        }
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
    t_SDREnum = new std::thread(&SDREnumerator::threadMain, sdrEnum);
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
    //if (appframe) { appframe->SetStatusText(message); }
   

}


void CubicSDR::setFrequency(long long freq) {
    long long rangeMin, rangeMax;
    if (sdrThread && sdrThread->getDeviceFrequencyRange(rangeMin, rangeMax)) {
        freq = clampTuneFrequency(freq, coreState.getOffset(), deviceTuneFloor(rangeMin, coreState.getSampleRate()), rangeMax);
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
        delete t_SDR;
        t_SDR = nullptr;
    }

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

void CubicSDR::reEnumerateDevices() {
    devicesReady.store(false);
    devs = nullptr;
    SDREnumerator::reset();
    t_SDREnum = new std::thread(&SDREnumerator::threadMain, sdrEnum);
}

void CubicSDR::setDevice(SDRDeviceInfo *dev, int waitMsForTermination) {

    sdrThread->terminate();
    sdrThread->isTerminated(waitMsForTermination);
    
    if (t_SDR) {
       t_SDR->join();
       delete t_SDR;
       t_SDR = nullptr;
    }
    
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
    config.setLastDeviceId(dev->getDeviceId());
    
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

        t_SDR = new std::thread(&SDRThread::threadMain, sdrThread);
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
    return sdrPostThread;
}

SDRThread *CubicSDR::getSDRThread() {
    return sdrThread;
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
    wxGetApp().getAppFrame()->notifyUpdateModemProperties();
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
    const wxString demodTitle("Set Demodulator Frequency (MHz default)");
    const wxString freqTitle("Set Center Frequency (MHz default)");
    const wxString bwTitle("Modem Bandwidth (150Hz - 500kHz, kHz default)");
    const wxString lpsTitle("Lines-Per-Second (1-1024)");
    const wxString avgTitle("Average Rate (0.1 - 0.99)");
    const wxString gainTitle("Gain Entry: "+wxGetApp().getActiveGainEntry());

    wxString title;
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
            if (wxGetApp().getActiveGainEntry().empty()) {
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
            initial = frequencyToStr(wxGetApp().getFrequency());
        }
    }

    if (targetMode == FDIALOG_TARGET_BANDWIDTH) {
        std::string lastDemodType = activeModem ? activeModem->getDemodulatorType()
                                               : wxGetApp().getDemodMgr().getLastDemodulatorType();
        if (lastDemodType == "USB" || lastDemodType == "LSB") {
            initial = frequencyToStr(wxGetApp().getDemodMgr().getLastBandwidth() / 2);
        } else {
            initial = frequencyToStr(wxGetApp().getDemodMgr().getLastBandwidth());
        }
    }

    if (targetMode == FDIALOG_TARGET_WATERFALL_LPS) {
        initial = std::to_string(wxGetApp().getAppFrame()->getWaterfallDataThread()->getLinesPerSecond());
    }

    if (targetMode == FDIALOG_TARGET_SPECTRUM_AVG) {
        initial = std::to_string(wxGetApp().getSpectrumProcessor()->getFFTAverageRate());
    }

    if (targetMode == FDIALOG_TARGET_GAIN) {
        if (!wxGetApp().getActiveGainEntry().empty()) {
            initial = std::to_string((int)wxGetApp().getGain(wxGetApp().getActiveGainEntry()));
        }
    }

    openDialog(targetMode, false, activeModem, title.ToStdString(), initial);
}

void CubicSDR::showLabelInput(DemodulatorInstancePtr demod) {

    DemodulatorInstancePtr selectedDemod = demod;

    if (selectedDemod != nullptr) {
        const wxString demodTitle("Edit Demodulator label");

        wxString labelStr = selectedDemod->getDemodulatorUserLabel();
        if (labelStr.empty()) {
            labelStr = selectedDemod->getDemodulatorType();
        }

        openDialog(FDIALOG_TARGET_DEFAULT, true, selectedDemod, demodTitle.ToStdString(),
            labelStr.ToUTF8().data());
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
    wxFileName exePath = wxFileName(wxStandardPaths::Get().GetExecutablePath());
    return exePath.GetPath().ToStdString();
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
    return wxStandardPaths::Get().GetUserDataDir().ToStdString();
}

void CubicSDR::showMessage(const std::string &title, const std::string &message) {
    wxMessageBox(message, title, wxICON_INFORMATION);
}

std::string CubicSDR::getClipboardText() {
    std::string text;
    if (wxTheClipboard->Open()) {
        if (wxTheClipboard->IsSupported(wxDF_UNICODETEXT) || wxTheClipboard->IsSupported(wxDF_TEXT)) {
            wxTextDataObject data;
            wxTheClipboard->GetData(data);
            text = data.GetText().ToStdString();
        }
        wxTheClipboard->Close();
    }
    return text;
}

void CubicSDR::setClipboardText(const std::string &text) {
    if (wxTheClipboard->Open()) {
        wxTheClipboard->SetData(new wxTextDataObject(wxString::FromUTF8(text.c_str())));
        wxTheClipboard->Close();
    }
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

int translateKeyCode(int code) {
    if (code >= WXK_NUMPAD0 && code <= WXK_NUMPAD9) {
        return SHELL_KEY_NUMPAD0 + (code - WXK_NUMPAD0);
    }
    if (code >= WXK_F1 && code <= WXK_F24) {
        return SHELL_KEY_F1 + (code - WXK_F1);
    }
    switch (code) {
    case WXK_BACK:
        return SHELL_KEY_BACK;
    case WXK_TAB:
        return SHELL_KEY_TAB;
    case WXK_RETURN:
        return SHELL_KEY_RETURN;
    case WXK_ESCAPE:
        return SHELL_KEY_ESCAPE;
    case WXK_SPACE:
        return SHELL_KEY_SPACE;
    case WXK_DELETE:
        return SHELL_KEY_DELETE;
    case WXK_INSERT:
        return SHELL_KEY_INSERT;
    case WXK_HOME:
        return SHELL_KEY_HOME;
    case WXK_END:
        return SHELL_KEY_END;
    case WXK_PAGEUP:
        return SHELL_KEY_PAGEUP;
    case WXK_PAGEDOWN:
        return SHELL_KEY_PAGEDOWN;
    case WXK_LEFT:
        return SHELL_KEY_LEFT;
    case WXK_UP:
        return SHELL_KEY_UP;
    case WXK_RIGHT:
        return SHELL_KEY_RIGHT;
    case WXK_DOWN:
        return SHELL_KEY_DOWN;
    case WXK_SHIFT:
        return SHELL_KEY_SHIFT;
    case WXK_CONTROL:
        return SHELL_KEY_CONTROL;
    case WXK_MENU:
        return SHELL_KEY_MENU;
    case WXK_WINDOWS_MENU:
        return SHELL_KEY_WINDOWS_MENU;
    case WXK_NUMPAD_ENTER:
        return SHELL_KEY_NUMPAD_ENTER;
    case WXK_NUMPAD_LEFT:
        return SHELL_KEY_NUMPAD_LEFT;
    case WXK_NUMPAD_UP:
        return SHELL_KEY_NUMPAD_UP;
    case WXK_NUMPAD_RIGHT:
        return SHELL_KEY_NUMPAD_RIGHT;
    case WXK_NUMPAD_DOWN:
        return SHELL_KEY_NUMPAD_DOWN;
    case WXK_NUMPAD_INSERT:
        return SHELL_KEY_NUMPAD_INSERT;
    case WXK_NUMPAD_DELETE:
        return SHELL_KEY_NUMPAD_DELETE;
    case WXK_NUMPAD_HOME:
        return SHELL_KEY_NUMPAD_HOME;
    case WXK_NUMPAD_END:
        return SHELL_KEY_NUMPAD_END;
    case WXK_NUMPAD_PAGEUP:
        return SHELL_KEY_NUMPAD_PAGEUP;
    case WXK_NUMPAD_PAGEDOWN:
        return SHELL_KEY_NUMPAD_PAGEDOWN;
    default:
        return code;
    }
}

KeyEvent translateKeyEvent(const wxKeyEvent &event, bool charHook) {
    KeyEvent key;
    key.code = translateKeyCode(event.GetKeyCode());
    key.unicode = event.GetUnicodeKey();
    key.shift = event.ShiftDown();
    key.ctrl = event.ControlDown();
    key.alt = event.AltDown();
    key.charHook = charHook;
    return key;
}

} // namespace

int CubicSDR::FilterEvent(wxEvent& event) {
    if (!appframe) {
        return -1;
    }

    if (event.GetEventType() == wxEVT_KEY_DOWN || event.GetEventType() == wxEVT_CHAR_HOOK) {
        bool wasOpen = dialogState().open;
        KeyEvent key = translateKeyEvent((wxKeyEvent&)event, event.GetEventType() == wxEVT_CHAR_HOOK);
        int result = appframe->OnGlobalKeyDown(key);
        if (!wasOpen && dialogState().open) {
            dialogState().suppressCharOnce = true;
        }
        return result;
    }

    if (event.GetEventType() == wxEVT_KEY_UP || event.GetEventType() == wxEVT_CHAR_HOOK) {
        KeyEvent key = translateKeyEvent((wxKeyEvent&)event, event.GetEventType() == wxEVT_CHAR_HOOK);
        return appframe->OnGlobalKeyUp(key);
    }

    if (event.GetEventType() == wxEVT_CHAR) {
        KeyEvent key = translateKeyEvent((wxKeyEvent&)event, false);
        return appframe->OnGlobalChar(key);
    }

    return -1;  // process normally
}

#ifdef USE_HAMLIB
RigThread *CubicSDR::getRigThread() {
    return rigThread;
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

        delete rigThread;
        rigThread = nullptr;
    }
    if (t_Rig) {
      
        delete t_Rig;
        t_Rig = nullptr;
    }

    rigThread = new RigThread();
    rigThread->initRig(rigModel, rigPort, rigSerialRate);
    rigThread->setControlMode(wxGetApp().getConfig()->getRigControlMode());
    rigThread->setFollowMode(wxGetApp().getConfig()->getRigFollowMode());
    rigThread->setCenterLock(wxGetApp().getConfig()->getRigCenterLock());
    rigThread->setFollowModem(wxGetApp().getConfig()->getRigFollowModem());

    t_Rig = new std::thread(&RigThread::threadMain, rigThread);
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

        delete rigThread;
        rigThread = nullptr;
    }

    if (t_Rig) {
       
        delete t_Rig;
        t_Rig = nullptr;
    }
}

bool CubicSDR::rigIsActive() {
    return (rigThread && !rigThread->isTerminated());
}

#endif
