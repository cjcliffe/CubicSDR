// Copyright (c) Charles J. Cliffe
// Copyright (c) 2026 Lukas Kohlfürst
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <string>

// SoapyAudio exposes sound inputs as SDR devices. Radios that send I/Q over
// USB audio put I on the left channel and Q on the right, mostly at 48 kHz,
// but the driver starts out in mono and the usual rate pick lands on the
// highest rate the sound system will resample to.
#define SOUND_CARD_IQ_SAMPLE_RATE 48000

#define SERIAL_IQ_DRIVER "serial"

inline bool isSoundCardDriver(const std::string &driver) {
    return driver == "audio";
}

// These radios set their own rate; the app only has to match it.
inline bool isRadioRateDriver(const std::string &driver) {
    return isSoundCardDriver(driver) || driver == SERIAL_IQ_DRIVER;
}

inline long defaultDeviceSampleRate(const std::string &driver, long preferredRate) {
    return isRadioRateDriver(driver) ? SOUND_CARD_IQ_SAMPLE_RATE : preferredRate;
}

// Opening a mono input in stereo fails, so only inputs known to be stereo
// leave the driver's own default.
inline std::string defaultSoundCardChannels(unsigned int inputChannels, const std::string &driverDefault) {
    return inputChannels >= 2 ? "stereo_iq" : driverDefault;
}
