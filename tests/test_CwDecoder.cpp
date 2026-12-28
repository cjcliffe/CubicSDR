// Copyright (c) Charles J. Cliffe
// Copyright (c) 2026 Lukas Kohlfürst
// SPDX-License-Identifier: GPL-2.0+

#include "doctest.h"
#include "modules/modem/analog/CwDecoder.h"
#include "CwSynth.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace {

const std::string CHARSET = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.,?'!/)&:;=+-_\"$@";

std::string decode(CwDecoder &dec, const std::vector<float> &audio) {
    std::string out;
    dec.process(audio.data(), audio.size(), out);
    return out;
}

std::string trimEnd(std::string s) {
    while (!s.empty() && s[s.size() - 1] == ' ') {
        s.erase(s.size() - 1);
    }
    return s;
}

bool endsWith(const std::string &s, const std::string &tail) {
    return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0;
}

std::vector<float> morse(const std::string &text, const cwsynth::Keying &key, const cwsynth::Channel &ch) {
    return cwsynth::audio(cwsynth::keying(text, key), ch);
}

} // namespace

TEST_SUITE("CwDecoder") {
    TEST_CASE("lookup matches the synthesizer for every supported character") {
        for (char c : CHARSET) {
            CAPTURE(c);
            REQUIRE(!cwsynth::encode(c).empty());
            CHECK(std::string(cwLookup(cwsynth::encode(c))) == std::string(1, c));
        }
    }

    TEST_CASE("prosigns decode and unknown codes read as a placeholder") {
        CHECK(std::string(cwLookup("...-.-")) == "<SK>");
        CHECK(std::string(cwLookup("-.--.")) == "<KN>");
        CHECK(std::string(cwLookup("-.-.-")) == "*");
        CHECK(std::string(cwLookup("..--")) == "*");
    }

    TEST_CASE("decodes every supported character from audio") {
        CwDecoder dec(48000.0, 650.0, 20.0);
        const std::string text = "ABCDEFGHIJ KLMNOPQRST UVWXYZ 0123456789 .,?'!/)& :;=+-_\"$@";
        CHECK(trimEnd(decode(dec, morse(text, cwsynth::Keying(), cwsynth::Channel()))) == text);
    }

    TEST_CASE("decodes clean text at the manual speed") {
        CwDecoder dec(48000.0, 650.0, 20.0);
        CHECK(trimEnd(decode(dec, morse("PARIS PARIS", cwsynth::Keying(), cwsynth::Channel()))) == "PARIS PARIS");
    }

    TEST_CASE("manual speed tolerates a nearby sending speed") {
        cwsynth::Keying key;
        key.wpm = 22.0;
        CwDecoder dec(48000.0, 650.0, 20.0);
        CHECK(trimEnd(decode(dec, morse("CQ DE TEST K", key, cwsynth::Channel()))) == "CQ DE TEST K");
    }

    TEST_CASE("auto speed tracks 8 to 45 WPM") {
        const double speeds[] = {8.0, 12.0, 25.0, 35.0, 45.0};
        for (double wpm : speeds) {
            CAPTURE(wpm);
            cwsynth::Keying key;
            key.wpm = wpm;
            CwDecoder dec(48000.0, 650.0, 20.0);
            dec.setAutoWpm(true);
            std::string out = decode(dec, morse("CQ CQ CQ DE TEST TEST K", key, cwsynth::Channel()));
            CHECK(endsWith(trimEnd(out), "DE TEST TEST K"));
            CHECK(std::fabs(dec.estimatedWpm() - wpm) / wpm < 0.1);
        }
    }

    TEST_CASE("no estimate before there is evidence") {
        CwDecoder dec(48000.0, 650.0, 20.0);
        dec.setAutoWpm(true);
        CHECK(dec.estimatedWpm() == 0.0);
        decode(dec, morse("E", cwsynth::Keying(), cwsynth::Channel()));
        CHECK(dec.estimatedWpm() == 0.0);
    }

    TEST_CASE("silence, noise and a steady carrier decode nothing") {
        std::vector<cwsynth::Segment> quiet = {{false, 10000.0}};
        CwDecoder dec(48000.0, 650.0, 20.0);
        dec.setAutoWpm(true);
        CHECK(decode(dec, cwsynth::audio(quiet, cwsynth::Channel())).empty());

        for (unsigned seed = 1; seed <= 3; seed++) {
            CAPTURE(seed);
            cwsynth::Channel noisy;
            noisy.noiseRms = 0.3;
            noisy.seed = seed;
            CwDecoder dn(48000.0, 650.0, 20.0);
            dn.setAutoWpm(true);
            CHECK(decode(dn, cwsynth::audio(quiet, noisy)).empty());
            CHECK(dn.estimatedWpm() == 0.0);
        }

        std::vector<cwsynth::Segment> carrier = {{false, 500.0}, {true, 3000.0}, {false, 2000.0}};
        CwDecoder dc(48000.0, 650.0, 20.0);
        CHECK(decode(dc, cwsynth::audio(carrier, cwsynth::Channel())).empty());
    }

    TEST_CASE("decodes through noise, hand-key jitter and a mistuned tone") {
        cwsynth::Keying key;
        key.wpm = 18.0;
        key.jitter = 0.1;
        for (unsigned seed = 1; seed <= 3; seed++) {
            CAPTURE(seed);
            key.seed = seed;
            cwsynth::Channel ch;
            ch.toneHz = 650.0 + (seed == 2 ? -40.0 : 40.0);
            ch.amp = 0.3;
            ch.noiseRms = 0.3;
            ch.seed = seed;
            CwDecoder dec(48000.0, 650.0, 20.0);
            dec.setAutoWpm(true);
            CHECK(endsWith(trimEnd(decode(dec, morse("CQ CQ DE TEST K", key, ch))), "DE TEST K"));
        }
    }

    TEST_CASE("keeps decoding through deep fading") {
        cwsynth::Channel ch;
        ch.noiseRms = 0.05;
        ch.fadeDepth = 0.7;
        ch.fadePeriodMs = 3000.0;
        CwDecoder dec(48000.0, 650.0, 20.0);
        std::string out = decode(dec, morse("CQ CQ DE TEST TEST TEST K", cwsynth::Keying(), ch));
        CHECK(endsWith(trimEnd(out), "TEST TEST TEST K"));
    }

    TEST_CASE("unknown codes decode as a placeholder and prosigns decode") {
        CwDecoder dec(48000.0, 650.0, 20.0);
        CHECK(trimEnd(decode(dec, morse("TEST [..--] TEST [...-.-] [-.--.]", cwsynth::Keying(), cwsynth::Channel())))
            == "TEST * TEST <SK> <KN>");
    }

    TEST_CASE("splitting the input does not change the result") {
        std::vector<float> audio = morse("CQ DE TEST K", cwsynth::Keying(), cwsynth::Channel());
        CwDecoder whole(48000.0, 650.0, 20.0);
        std::string expected = decode(whole, audio);
        CwDecoder parts(48000.0, 650.0, 20.0);
        std::string out;
        cwsynth::Lcg rng(7);
        size_t pos = 0;
        while (pos < audio.size()) {
            size_t n = std::min(audio.size() - pos, (size_t)(1 + rng.uniform() * 3000.0));
            parts.process(audio.data() + pos, n, out);
            pos += n;
        }
        CHECK(out == expected);
    }

    TEST_CASE("reset drops a partial character; unchanged settings do not reset") {
        cwsynth::Keying key;
        key.tailMs = 0.0;
        std::vector<float> letter = morse("T", key, cwsynth::Channel());
        std::vector<cwsynth::Segment> quiet = {{false, 1000.0}};
        std::vector<float> silence = cwsynth::audio(quiet, cwsynth::Channel());

        CwDecoder dec(48000.0, 650.0, 20.0);
        decode(dec, letter);
        dec.setTone(650.0);
        dec.setWpm(20.0);
        CHECK(decode(dec, silence) == "T ");

        decode(dec, letter);
        dec.reset();
        CHECK(decode(dec, silence).empty());

        decode(dec, letter);
        dec.setTone(700.0);
        CHECK(decode(dec, silence).empty());
    }

    TEST_CASE("works at 44.1 kHz") {
        cwsynth::Channel ch;
        ch.rate = 44100.0;
        CwDecoder dec(44100.0, 650.0, 20.0);
        CHECK(trimEnd(decode(dec, morse("CQ DE TEST K", cwsynth::Keying(), ch))) == "CQ DE TEST K");
    }

    TEST_CASE("stretched intra-character gaps stay inside the character") {
        const double dot = 60.0;
        std::vector<cwsynth::Segment> segs = {{false, 500.0}};
        auto element = [&](bool down, double units) { segs.push_back({down, units * dot}); };
        element(true, 1.0);
        element(false, 2.2);
        element(true, 1.0);
        element(false, 2.2);
        element(true, 1.0);
        element(false, 3.0);
        element(true, 3.0);
        element(false, 2.2);
        element(true, 3.0);
        element(false, 2.2);
        element(true, 3.0);
        element(false, 3.0);
        element(true, 1.0);
        element(false, 2.2);
        element(true, 1.0);
        element(false, 2.2);
        element(true, 1.0);
        segs.push_back({false, 1500.0});
        CwDecoder dec(48000.0, 650.0, 20.0);
        CHECK(trimEnd(decode(dec, cwsynth::audio(segs, cwsynth::Channel()))) == "SOS");
    }

    TEST_CASE("auto speed follows a change mid-stream") {
        cwsynth::Keying slow;
        slow.wpm = 15.0;
        cwsynth::Keying fast;
        fast.wpm = 30.0;
        std::vector<cwsynth::Segment> tl = cwsynth::keying("CQ CQ", slow);
        std::vector<cwsynth::Segment> second = cwsynth::keying("CQ CQ CQ DE TEST TEST K", fast);
        tl.insert(tl.end(), second.begin(), second.end());
        CwDecoder dec(48000.0, 650.0, 20.0);
        dec.setAutoWpm(true);
        std::string out = trimEnd(decode(dec, cwsynth::audio(tl, cwsynth::Channel())));
        CAPTURE(out);
        CAPTURE(dec.estimatedWpm());
        CHECK(endsWith(out, "CQ DE TEST TEST K"));
        CHECK(std::fabs(dec.estimatedWpm() - 30.0) / 30.0 < 0.1);
    }

    TEST_CASE("pumped and bursty noise decode nothing") {
        auto noiseAudio = [](unsigned seed, bool bursty) {
            cwsynth::Lcg rng(seed);
            std::vector<float> out;
            const double rate = 48000.0;
            for (size_t n = 0; n < (size_t)(rate * 20.0); n++) {
                double t = (double)n / rate;
                double g;
                if (bursty) {
                    g = fmod(t, 2.0) < 0.2 ? 5.0 : 1.0;
                } else {
                    g = 1.0 + 0.8 * std::sin(2.0 * cwsynth::PI * 0.3 * t);
                    if (((size_t)(t / 2.0) & 1) != 0) {
                        g *= 2.0;
                    }
                }
                out.push_back((float)(0.3 * g * rng.gauss()));
            }
            return out;
        };
        CwDecoder pumped(48000.0, 650.0, 20.0);
        pumped.setAutoWpm(true);
        CHECK(decode(pumped, noiseAudio(99, false)).empty());
        CHECK(pumped.estimatedWpm() == 0.0);
        CwDecoder crashes(48000.0, 650.0, 20.0);
        crashes.setAutoWpm(true);
        CHECK(decode(crashes, noiseAudio(4242, true)).empty());
        CHECK(crashes.estimatedWpm() == 0.0);
    }
}
