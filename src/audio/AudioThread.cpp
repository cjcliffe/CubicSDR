// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "AudioThread.h"
#include <vector>
#include <algorithm>
#include "AppServices.h"
#include "DemodulatorMgr.h"
#include "AppConfig.h"
#include "DemodulatorInstance.h"
#include <mutex>
#include <chrono>

//50 ms
#define HEARTBEAT_CHECK_PERIOD_MICROS (50 * 1000) 

std::map<int, std::unique_ptr<AudioThread>> AudioThread::deviceController;

std::map<int, int> AudioThread::deviceSampleRate;

std::recursive_mutex AudioThread::m_device_mutex;

AudioThread::AudioThread() : IOThread(), nBufferFrames(1024), sampleRate(0) {

    underflowCount = 0;
    active.store(false);
    outputDevice.store(-1);
}

AudioThread::~AudioThread() {
    
    if (controllerThread != nullptr) {

        //
        //NOT PROTECTED by m_mutex on purpose, to prevent deadlocks with controllerThread
        // it doesn't matter, it is only called when all "normal" audio threads are detached from the controller.
        //

        terminate();
        controllerThread->join();
        controllerThread.reset();
    }
}

std::recursive_mutex & AudioThread::getMutex()
{
    return m_mutex;
}

void AudioThread::attachControllerThread(std::unique_ptr<std::thread> controllerThread_in) {
    controllerThread = std::move(controllerThread_in);
}

// A (re)started stream rebuilds every mixer's stall margin from the next
// production; a newly bound mixer is reset alone in bindThread so joining
// one demod never mutes the others.
void AudioThread::resetAllPrebuffers() {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);

    for (auto srcmix : boundThreads) {
        srcmix->mixer.reset();
    }
}

void AudioThread::bindThread(AudioThread *other) {

    std::lock_guard<std::recursive_mutex> lock(m_mutex);

    if (std::find(boundThreads.begin(), boundThreads.end(), other) == boundThreads.end()) {
        boundThreads.push_back(other);
        // A newly bound mixer rebuilds its stall margin from the next
        // production and drops anything held from a past activation.
        other->mixer.reset();
    }
}

void AudioThread::removeThread(AudioThread *other) {

    std::lock_guard<std::recursive_mutex> lock(m_mutex);

    auto i = std::find(boundThreads.begin(), boundThreads.end(), other);

    if (i != boundThreads.end()) {
        boundThreads.erase(i);
    }
}

void AudioThread::deviceCleanup() {
    //
    //NOT PROTECTED by m_device_mutex on purpose, to prevent deadlocks with i->second->controllerThread
    // it doesn't matter, it is only called when all "normal" audio threads are detached from the controller.
    // 
    deviceController.clear();
}

static int audioCallback(void *outputBuffer, void * /* inputBuffer */, unsigned int nBufferFrames, double /* streamTime */, RtAudioStreamStatus status,
    void *userData) {

    float *out = (float*)outputBuffer;

    //Zero output buffer in all cases: this allow to mute audio if no AudioThread data is 
    //actually active.
    ::memset(out, 0, (size_t)nBufferFrames * 2 * sizeof(float));

    //src in the controller thread:
    auto *src = (AudioThread *)userData;

    //by construction, src is a controller thread, from deviceController:
    std::lock_guard<std::recursive_mutex> lock(src->getMutex());

    if (src->isTerminated()) {
        return 1;
    }

    if (status) {
        std::cout << "Audio buffer underflow.." << (src->underflowCount++) << std::endl << std::flush;
    }

    double peak = 0.0;

    int deviceRate = src->getSampleRate();

    //Process the bound threads audio:
    for (size_t j = 0; j < src->boundThreads.size(); j++) {

        AudioThread *srcmix = src->boundThreads[j];

        //lock every single boundThread srcmix in succession the time we process 
        //its audio samples.
        std::lock_guard<std::recursive_mutex> lock(srcmix->getMutex());

        if (srcmix->isTerminated() || !srcmix->mixer.inputQueue || !srcmix->isActive()) {
            continue;
        }

        peak += AudioMixer::mixVoice(srcmix->mixer, out, nBufferFrames, deviceRate);
    }

    AudioMixer::normalize(out, nBufferFrames, peak);

    return 0;
}

// RtAudio 6.x reports stream failures as return codes; warnings already go
// to stderr, so callers only act on real errors.
static bool audioFailed(RtAudioErrorType rc) {
    return rc != RTAUDIO_NO_ERROR && rc != RTAUDIO_WARNING;
}

void AudioThread::enumerateDevices(std::vector<RtAudio::DeviceInfo> &devs) {
    RtAudio endac;

    std::vector<unsigned int> deviceIds = endac.getDeviceIds();

    for (unsigned int id : deviceIds) {
        RtAudio::DeviceInfo info = endac.getDeviceInfo(id);

        devs.push_back(info);

        std::cout << std::endl;

        std::cout << "Audio Device #" << info.ID << " " << info.name << std::endl;
        std::cout << "\tDefault Output? " << (info.isDefaultOutput ? "Yes" : "No") << std::endl;
        std::cout << "\tDefault Input? " << (info.isDefaultInput ? "Yes" : "No") << std::endl;
        std::cout << "\tInput channels: " << info.inputChannels << std::endl;
        std::cout << "\tOutput channels: " << info.outputChannels << std::endl;
        std::cout << "\tDuplex channels: " << info.duplexChannels << std::endl;

        std::cout << "\t" << "Native formats:" << std::endl;
        RtAudioFormat nFormats = info.nativeFormats;
        if (nFormats & RTAUDIO_SINT8) {
            std::cout << "\t\t8-bit signed integer." << std::endl;
        }
        if (nFormats & RTAUDIO_SINT16) {
            std::cout << "\t\t16-bit signed integer." << std::endl;
        }
        if (nFormats & RTAUDIO_SINT24) {
            std::cout << "\t\t24-bit signed integer." << std::endl;
        }
        if (nFormats & RTAUDIO_SINT32) {
            std::cout << "\t\t32-bit signed integer." << std::endl;
        }
        if (nFormats & RTAUDIO_FLOAT32) {
            std::cout << "\t\t32-bit float normalized between plus/minus 1.0." << std::endl;
        }
        if (nFormats & RTAUDIO_FLOAT64) {
            std::cout << "\t\t64-bit float normalized between plus/minus 1.0." << std::endl;
        }

        std::vector<unsigned int>::iterator srate;

        std::cout << "\t" << "Supported sample rates:" << std::endl;

        for (srate = info.sampleRates.begin(); srate != info.sampleRates.end(); srate++) {
            std::cout << "\t\t" << (*srate) << "hz" << std::endl;
        }

        std::cout << std::endl;
    }
}

void AudioThread::setDeviceSampleRate(int deviceId, int sampleRate) {

    AudioThread* matchingControllerThread = nullptr;

    //scope lock here to minimize the common unique static lock contention
    {
        std::lock_guard<std::recursive_mutex> lock(m_device_mutex);

        if (deviceController.find(deviceId) != deviceController.end()) {

            matchingControllerThread = deviceController[deviceId].get();
        }
    }

    //out-of-lock test
    if (matchingControllerThread != nullptr) {

        AudioThreadCommand refreshDevice;
        refreshDevice.cmdType = AudioThreadCommand::Type::AUDIO_THREAD_CMD_SET_SAMPLE_RATE;
        refreshDevice.int_value = sampleRate;
        //VSO : blocking push !
        matchingControllerThread->getCommandQueue()->push(refreshDevice);
    }
}

void AudioThread::setBufferFrames(int frames) {
    if (frames != 512 && frames != 1024 && frames != 2048 && frames != 4096) {
        frames = 1024;
    }

    std::vector<AudioThread *> controllers;

    //scope lock here to minimize the common unique static lock contention
    {
        std::lock_guard<std::recursive_mutex> lock(m_device_mutex);

        for (auto &entry : deviceController) {
            controllers.push_back(entry.second.get());
        }
    }

    //out-of-lock dispatch
    for (auto controller : controllers) {
        AudioThreadCommand command;
        command.cmdType = AudioThreadCommand::Type::AUDIO_THREAD_CMD_SET_BUFFER_FRAMES;
        command.int_value = frames;
        controller->getCommandQueue()->push(command);
    }
}

void AudioThread::setSampleRate(int sampleRate_in) {

    bool thisIsAController = false;

    //scope lock here to minimize the common unique static lock contention
    {
        std::lock_guard<std::recursive_mutex> lock(m_device_mutex);

        if (deviceController[outputDevice.load()].get() == this) {
            thisIsAController = true;
            deviceSampleRate[outputDevice.load()] = sampleRate_in;
        }
    }

    std::lock_guard<std::recursive_mutex> lock(m_mutex);

    if (thisIsAController) {

        if (audioFailed(dac.stopStream())) {
            std::cout << "AudioThread: failed to stop stream for sample-rate switch." << std::endl;
            return;
        }
        dac.closeStream();

        //Set bounded sample rate:
        for (auto srcmix : boundThreads) {
            srcmix->setSampleRate(sampleRate_in);
        }

        //make a local copy, snapshot of the list of demodulators
        std::vector<DemodulatorInstancePtr> demodulators = GetAppServices().getDemodMgr().getDemodulators();

        for (const auto& demod : demodulators) {
            if (demod->getOutputDevice() == outputDevice.load()) {
                demod->setAudioSampleRate(sampleRate_in);
            }
        }

        if (audioFailed(dac.openStream(&parameters, nullptr, RTAUDIO_FLOAT32, sampleRate_in, &nBufferFrames, &audioCallback, (void *)this, &opts))) {
            std::cout << "AudioThread: failed to open stream for sample-rate switch." << std::endl;
            return;
        }
        if (audioFailed(dac.startStream())) {
            std::cout << "AudioThread: failed to start stream for sample-rate switch." << std::endl;
            return;
        }
        resetAllPrebuffers();
    }

    sampleRate = sampleRate_in;
}

void AudioThread::reopenWithBufferFrames(int frames) {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);

    //Only controllers own a stream; bound threads share it.
    if (controllerThread == nullptr) {
        return;
    }

    nBufferFrames = (unsigned int)frames;

    if (audioFailed(dac.stopStream())) {
        std::cout << "AudioThread: failed to stop stream for buffer-size switch." << std::endl;
        return;
    }
    dac.closeStream();
    if (audioFailed(dac.openStream(&parameters, nullptr, RTAUDIO_FLOAT32, sampleRate, &nBufferFrames, &audioCallback, (void *)this, &opts))) {
        std::cout << "AudioThread: failed to open stream for buffer-size switch." << std::endl;
        return;
    }
    if (audioFailed(dac.startStream())) {
        std::cout << "AudioThread: failed to start stream for buffer-size switch." << std::endl;
        return;
    }
    resetAllPrebuffers();
}

int AudioThread::getSampleRate() {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);

    return sampleRate;
}

void AudioThread::setupDevice(int deviceId) {

    //global lock to setup the device...
    std::lock_guard<std::recursive_mutex> lock(m_device_mutex);

    parameters.deviceId = deviceId;
    parameters.nChannels = 2;
    parameters.firstChannel = 0;

    opts.streamName = "CubicSDR Audio Output";

    if (deviceController.find(outputDevice.load()) != deviceController.end()) {
        //'this' is not the controller, so remove it from the bounded list:
        //beware, we must take the controller mutex, because the audio callback may use the list of bounded
        //threads at that moment:
        std::lock_guard<std::recursive_mutex> lock(deviceController[outputDevice.load()]->getMutex());

        deviceController[outputDevice.load()]->removeThread(this);
    }
#ifndef _MSC_VER
    opts.priority = sched_get_priority_max(SCHED_FIFO);
#endif
    //    opts.flags = RTAUDIO_MINIMIZE_LATENCY;
    opts.flags = RTAUDIO_SCHEDULE_REALTIME;

    if (deviceSampleRate.find(parameters.deviceId) != deviceSampleRate.end()) {
        sampleRate = deviceSampleRate[parameters.deviceId];
    }
    else {
        std::cout << "Error, device sample rate wasn't initialized?" << std::endl;
        return;
        //            sampleRate = AudioThread::getDefaultAudioSampleRate();
        //            deviceSampleRate[parameters.deviceId] = sampleRate;
    }

    //Create a new controller:
    if (deviceController.find(parameters.deviceId) == deviceController.end()) {

        //Create a new controller thread for parameters.deviceId:
        auto newController = std::make_unique<AudioThread>();

        newController->setInitOutputDevice(parameters.deviceId, sampleRate);
        newController->bindThread(this);
        newController->attachControllerThread(
            std::make_unique<std::thread>(&AudioThread::threadMain, newController.get()));

        deviceController[parameters.deviceId] = std::move(newController);
    }
    else if (deviceController[parameters.deviceId].get() == this) {

        //Attach callback
        nBufferFrames = (unsigned int)GetAppServices().getConfig()->getAudioBufferFrames();
        if (audioFailed(dac.openStream(&parameters, nullptr, RTAUDIO_FLOAT32, sampleRate, &nBufferFrames, &audioCallback, (void *)this, &opts))) {
            std::cout << "AudioThread: failed to open stream for device." << std::endl;
            return;
        }
        if (audioFailed(dac.startStream())) {
            std::cout << "AudioThread: failed to start stream for device." << std::endl;
            return;
        }
        resetAllPrebuffers();
    }
    else {
        //we are a bound thread, add ourselves to the controller deviceController[parameters.deviceId].
        //beware, we must take the controller mutex, because the audio callback may use the list of bounded
        //threads at that moment:
        std::lock_guard<std::recursive_mutex> lock(deviceController[parameters.deviceId]->getMutex());

        deviceController[parameters.deviceId]->bindThread(this);
    }
    active = true;
    if (deviceId != -1) {
        outputDevice = deviceId;
    }
}

int AudioThread::getOutputDevice() {

    std::lock_guard<std::recursive_mutex> lock(m_mutex);

    if (outputDevice == -1) {
        return dac.getDefaultOutputDevice();
    }
    return outputDevice;
}

void AudioThread::setInitOutputDevice(int deviceId, int sampleRate_in) {

    //global lock 
    std::lock_guard<std::recursive_mutex> lock(m_device_mutex);

    outputDevice = deviceId;
    if (sampleRate_in == -1) {
        if (deviceSampleRate.find(parameters.deviceId) != deviceSampleRate.end()) {
            sampleRate_in = deviceSampleRate[deviceId];
        }
    }
    else {
        deviceSampleRate[deviceId] = sampleRate_in;
    }
    sampleRate = sampleRate_in;
}

void AudioThread::run() {
#ifdef __APPLE__
    pthread_t tID = pthread_self();	 // ID of this thread
    int priority = sched_get_priority_max(SCHED_RR) - 1;
    sched_param prio = { priority }; // scheduling priority of thread
    pthread_setschedparam(tID, SCHED_RR, &prio);
#endif

    //    std::cout << "Audio thread initializing.." << std::endl;

    if (dac.getDeviceCount() < 1) {
        std::cout << "No audio devices found!" << std::endl;
        return;
    }

    setupDevice((outputDevice.load() == -1) ? (dac.getDefaultOutputDevice()) : outputDevice.load());

    //    std::cout << "Audio thread started." << std::endl;

    mixer.inputQueue = std::static_pointer_cast<AudioThreadInputQueue>(getInputQueue("AudioDataInput"));

    //Infinite loop, witing for commands or for termination
    while (!stopping) {
        AudioThreadCommand command;

        if (!cmdQueue.pop(command, HEARTBEAT_CHECK_PERIOD_MICROS)) {
            continue;
        }

        if (command.cmdType == AudioThreadCommand::Type::AUDIO_THREAD_CMD_SET_DEVICE) {
            setupDevice(command.int_value);
        }
        if (command.cmdType == AudioThreadCommand::Type::AUDIO_THREAD_CMD_SET_SAMPLE_RATE) {
            setSampleRate(command.int_value);
        }
        if (command.cmdType == AudioThreadCommand::Type::AUDIO_THREAD_CMD_SET_BUFFER_FRAMES) {
            reopenWithBufferFrames(command.int_value);
        }
    } //end while

    // Drain any remaining inputs, with a non-blocking pop
    if (mixer.inputQueue != nullptr) {
        mixer.inputQueue->flush();
    }

    //Nullify currentInput...
    mixer.currentInput = nullptr;

    //Stop : Retrieve the matching controlling thread in a scope lock:
    AudioThread* controllerMatchingThread = nullptr;
    {
        std::lock_guard<std::recursive_mutex> global_lock(m_device_mutex);
        auto found = deviceController.find(parameters.deviceId);
        if (found != deviceController.end()) {
            controllerMatchingThread = found->second.get();
        }
    }

    if (controllerMatchingThread != nullptr && controllerMatchingThread != this) {
        //'this' is not the controller, so remove it from the bounded list:
        //beware, we must take the controller mutex, because the audio callback may use the list of bounded
        //threads at that moment:
        std::lock_guard<std::recursive_mutex> lock(controllerMatchingThread->getMutex());

        controllerMatchingThread->removeThread(this);
    }
    else {
        // 'this' is a controller thread:
        if (dac.isStreamOpen()) {
            if (audioFailed(dac.stopStream())) {
                std::cout << "AudioThread: failed to stop stream during teardown." << std::endl;
            }
        }
        dac.closeStream();
    }

    //    std::cout << "Audio thread done." << std::endl;
}

void AudioThread::terminate() {
    IOThread::terminate();
}

bool AudioThread::isActive() {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);

    return active;
}

void AudioThread::setActive(bool state) {

    AudioThread* matchingControllerThread = nullptr;

    std::lock_guard<std::recursive_mutex> lock(m_mutex);

    //scope lock here to minimize the common unique static lock contention
    {
        std::lock_guard<std::recursive_mutex> lock(m_device_mutex);

        if (deviceController.find(parameters.deviceId) != deviceController.end()) {

            matchingControllerThread = deviceController[parameters.deviceId].get();
        }
    }

    if (matchingControllerThread == nullptr) {
        return;
    }

    // Flush before (un)binding: the bind opens the mixing window, so
    // activating onto a stale backlog would play pre-activation audio.
    if (mixer.inputQueue) {
        mixer.inputQueue->flush();
    }

    if (state && !active && mixer.inputQueue) {
        matchingControllerThread->bindThread(this);
    }
    else if (!state && active) {
        matchingControllerThread->removeThread(this);
    }
    active = state;
}

AudioThreadCommandQueue *AudioThread::getCommandQueue() {
    return &cmdQueue;
}

void AudioThread::setGain(float gain_in) {

    if (gain_in < 0.0) {
        gain_in = 0.0;
    }
    if (gain_in > 2.0) {
        gain_in = 2.0;
    }
    mixer.gain = gain_in;
}
