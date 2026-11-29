// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "DemodulatorWorkerThread.h"
#include "AppServices.h"
#include "ResampleGuard.h"
#include <iostream>

//50 ms
#define HEARTBEAT_CHECK_PERIOD_MICROS (50 * 1000) 

DemodulatorWorkerThread::DemodulatorWorkerThread() : IOThread(),
         cModem(nullptr), cModemKit(nullptr) {
}

DemodulatorWorkerThread::~DemodulatorWorkerThread() = default;

void DemodulatorWorkerThread::run() {

//    std::cout << "Demodulator worker thread started.." << std::endl;
    
    commandQueue = std::static_pointer_cast<DemodulatorThreadWorkerCommandQueue>(getInputQueue("WorkerCommandQueue"));
    resultQueue = std::static_pointer_cast<DemodulatorThreadWorkerResultQueue>(getOutputQueue("WorkerResultQueue"));
    
    while (!stopping) {
        bool filterChanged = false;
        bool makeDemod = false;
        DemodulatorWorkerThreadCommand filterCommand, demodCommand;
        DemodulatorWorkerThreadCommand command;

        bool done = false;
        //Beware of the subtility here,
        //we are waiting for the first command to show up (blocking!)
        //then consuming the commands until done. 
        while (!done && !stopping) {

            if (!commandQueue->pop(command, HEARTBEAT_CHECK_PERIOD_MICROS)) {
                continue;
            }

            switch (command.cmd) {
                case DemodulatorWorkerThreadCommand::Type::DEMOD_WORKER_THREAD_CMD_BUILD_FILTERS:
                    filterChanged = true;
                    filterCommand = command;
                    break;
                case DemodulatorWorkerThreadCommand::Type::DEMOD_WORKER_THREAD_CMD_MAKE_DEMOD:
                    makeDemod = true;
                    demodCommand = command;
                    break;
                default:
                    break;
            }
            done = commandQueue->empty();
        } //end while done.

        if ((makeDemod || filterChanged) && !stopping) {
            DemodulatorWorkerThreadResult result(DemodulatorWorkerThreadResult::Type::DEMOD_WORKER_THREAD_RESULT_FILTERS);
            
            
            if (filterCommand.sampleRate) {
                result.sampleRate = filterCommand.sampleRate;
            }
            
            if (makeDemod) {
                cModem = Modem::makeModem(demodCommand.demodType);
                cModemName = cModem->getName();
                cModemType = cModem->getType();
                if (!demodCommand.settings.empty()) {
                    cModem->writeSettings(demodCommand.settings);
                }
                result.sampleRate = demodCommand.sampleRate;
                GetAppServices().notifyUpdateModemProperties();
            }
            result.modem = cModem;

            if (makeDemod && demodCommand.bandwidth && demodCommand.audioSampleRate > 0) {
                if (cModem != nullptr) {
                    result.bandwidth = cModem->checkSampleRate(demodCommand.bandwidth, demodCommand.audioSampleRate);
                    long long floorBw = minResampleBandwidth(result.sampleRate);
                    if ((long long)result.bandwidth < floorBw) {
                        std::cout << "DemodulatorWorkerThread: bandwidth raised to " << floorBw << " for resampler stage budget." << std::endl << std::flush;
                        result.bandwidth = (unsigned int)floorBw;
                    }
                    cModemKit = cModem->buildKit(result.bandwidth, demodCommand.audioSampleRate);
                } else {
                    cModemKit = nullptr;
                }
            } else if (filterChanged && filterCommand.bandwidth && filterCommand.audioSampleRate > 0) {
                if (cModem != nullptr) {
                    result.bandwidth = cModem->checkSampleRate(filterCommand.bandwidth, filterCommand.audioSampleRate);
                    long long floorBw = minResampleBandwidth(result.sampleRate);
                    if ((long long)result.bandwidth < floorBw) {
                        std::cout << "DemodulatorWorkerThread: bandwidth raised to " << floorBw << " for resampler stage budget." << std::endl << std::flush;
                        result.bandwidth = (unsigned int)floorBw;
                    }
                    cModemKit = cModem->buildKit(result.bandwidth, filterCommand.audioSampleRate);
                } else {
                    cModemKit = nullptr;
                }
            } else if (makeDemod) {
                cModemKit = nullptr;
            }
            if (cModem != nullptr) {
                cModem->clearRebuildKit();
            }
            
            float As = 60.0f;         // stop-band attenuation [dB]
            
            if (cModem && result.sampleRate && result.bandwidth) {
                result.bandwidth = cModem->checkSampleRate(result.bandwidth, makeDemod?demodCommand.audioSampleRate:filterCommand.audioSampleRate);
                result.iqResampleRatio = clampResampleRatio((double) (result.bandwidth) / (double) result.sampleRate);
                result.iqResampler = msresamp_crcf_create(result.iqResampleRatio, As);
                if (!result.iqResampler) {
                    std::cout << "DemodulatorWorkerThread: msresamp_create failed; keeping current filters." << std::endl << std::flush;
                }
            }

            result.modemKit = cModemKit;
            result.modemType = cModemType;
            result.modemName = cModemName;
            
            //VSO: blocking push
            resultQueue->push(result);
        }
    }
//    std::cout << "Demodulator worker thread done." << std::endl;
}

void DemodulatorWorkerThread::terminate() {
    IOThread::terminate();
    //unblock the push()
    resultQueue->flush();
    commandQueue->flush();
}
