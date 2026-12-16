#pragma once
#include "AudioOutput.h"
#include "NFS3/PoliceRadio.h"
#include <algorithm>
#include <atomic>
#include <cmath>

namespace OpenNFS {
    class SirenPlayback final : public AudioSource {
      public:
        static constexpr unsigned OutputRate = 44100;
        NFS3::PoliceRadio radio;
        void Set(float volume, float pan) noexcept {
            m_volume.store(std::clamp(volume, 0.f, 1.f), std::memory_order_relaxed);
            m_pan.store(std::clamp(pan, -1.f, 1.f), std::memory_order_relaxed);
        }
        void Render(std::span<float> stereo) noexcept override {
            float const target = m_volume.load(std::memory_order_relaxed), pan = m_pan.load(std::memory_order_relaxed);
            if (radio.wail) {
                std::fill(stereo.begin(), stereo.end(), 0.f);
                if (!wail.Playing()) wail.Start(*radio.wail);
                if (radio.yelp && !yelp.Playing()) yelp.Start(*radio.yelp);
                for (std::size_t i=0; i+1<stereo.size(); i+=2) {
                    m_level += (target-m_level)*.0005f;
                    blend += ((radio.yelp && target>.92f ? 1.f : 0.f)-blend)*.001f;
                    float left=.19f*m_level*(1.f-std::max(0.f,pan)*.7f);
                    float right=.19f*m_level*(1.f+std::min(0.f,pan)*.7f);
                    wail.Mix(stereo.subspan(i,2),OutputRate,4096,left*(1-blend),right*(1-blend));
                    yelp.Mix(stereo.subspan(i,2),OutputRate,4096,left*blend,right*blend);
                }
                radio.Mix(stereo,OutputRate);
                return;
            }
            for (std::size_t i = 0; i + 1 < stereo.size(); i += 2) {
                m_level += (target - m_level) * .0005f;
                m_time += 1.f / OutputRate;
                // Wail: pitch sweeps 420 -> 820 Hz and back every 4.5 s (owner: the first version was too shrill).
                float const sweep = .5f - .5f * std::cos(m_time * 2.f * 3.14159265f / 4.5f);
                float const frequency = 420.f + 400.f * sweep;
                m_phase += frequency / OutputRate;
                m_phase -= std::floor(m_phase);
                // Mostly sine with a soft second harmonic, then a gentle low-pass: no harsh edge.
                float const x = m_phase * 2.f * 3.14159265f;
                float const raw = std::sin(x) + .25f * std::sin(2.f * x);
                m_smooth += (raw - m_smooth) * .25f;
                float const tone = m_smooth * .12f * m_level;
                stereo[i] = tone * (1.f - std::max(0.f, pan) * .7f);
                stereo[i + 1] = tone * (1.f + std::min(0.f, pan) * .7f);
            }
            radio.Mix(stereo,OutputRate);
        }

      private:
        SampleVoice wail, yelp;
        float blend{};
        std::atomic<float> m_volume{0}, m_pan{0};
        float m_level{}, m_time{}, m_phase{}, m_smooth{};
    };
} // namespace OpenNFS
