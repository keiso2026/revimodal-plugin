// Headless tests for ReviModal. Build with
// -DREVIMODAL_BUILD_TESTS=ON. Covers the shared skeleton
// (snapshots, user presets, A/B, preset count, editor preset-menu
// sequences) and the modal DSP core from SPEC.md section 9:
// fundamental frequency / T60, excitation brightness (Mallet,
// velocity), strike-position mode suppression, note-off / pedal /
// re-strike / voice stealing, pickup bark, 32-voice CPU load,
// finiteness at parameter extremes.
#include <JuceHeader.h>
#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"
#include "../Source/ParameterSnapshot.h"
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdio>
namespace {
constexpr double SR = 48000.0;
constexpr double PI = 3.141592653589793;
int failures = 0; int checks = 0;
void check (bool ok, const char* what) { ++checks; std::printf ("%s %s\n", ok ? "PASS" : "FAIL", what); if (! ok) ++failures; }
void info (const char* what, double value) { std::printf ("  [info] %s = %.4f\n", what, value); }
using P = ReviModalAudioProcessor;
void setParam (P& p, const char* id, float v) { if (auto* pr = p.getValueTreeState().getParameter (id)) pr->setValueNotifyingHost (pr->convertTo0to1 (v)); }
float getParam (P& p, const char* id) { return p.getValueTreeState().getRawParameterValue (id)->load(); }

struct Audio { std::vector<float> l, r; bool finite = true; double peak = 0; };

Audio renderDSP (keisoplug::PluginDSP& dsp, const keisoplug::ModalParams& params, double seconds)
{
    const int bs = 512;
    const int total = (int) std::lround (seconds * SR);
    Audio a; a.l.assign ((size_t) total, 0.0f); a.r.assign ((size_t) total, 0.0f);
    for (int pos = 0; pos < total; pos += bs)
    {
        const int len = std::min (bs, total - pos);
        dsp.render (a.l.data() + pos, a.r.data() + pos, len, params);
    }
    for (float s : a.l) { if (! std::isfinite (s)) a.finite = false; a.peak = std::max (a.peak, (double) std::abs (s)); }
    for (float s : a.r) { if (! std::isfinite (s)) a.finite = false; a.peak = std::max (a.peak, (double) std::abs (s)); }
    return a;
}
// Let block-rate parameter smoothing settle before striking a note.
void settleDSP (keisoplug::PluginDSP& dsp, const keisoplug::ModalParams& params)
{ renderDSP (dsp, params, 0.25); }

double rmsRange (const std::vector<float>& x, double t0, double t1)
{
    const int a = juce::jlimit (0, (int) x.size(), (int) (t0 * SR));
    const int b = juce::jlimit (a, (int) x.size(), (int) (t1 * SR));
    double sum = 0; for (int i = a; i < b; ++i) sum += (double) x[(size_t) i] * x[(size_t) i];
    return std::sqrt (sum / std::max (1, b - a));
}
// Hann-windowed single-frequency amplitude (relative units).
double goertzel (const std::vector<float>& x, double t0, double t1, double freq)
{
    const int a = juce::jlimit (0, (int) x.size(), (int) (t0 * SR));
    const int b = juce::jlimit (a, (int) x.size(), (int) (t1 * SR));
    const int n = b - a; if (n <= 0) return 0;
    std::complex<double> sum { 0, 0 };
    for (int i = 0; i < n; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2 * PI * i / std::max (1, n - 1));
        sum += (double) x[(size_t) (a + i)] * w
             * std::exp (std::complex<double> (0, -2 * PI * freq * i / SR));
    }
    return 4.0 * std::abs (sum) / n;
}
double peakFreqNear (const std::vector<float>& x, double t0, double t1, double lo, double hi)
{
    double bestF = lo, bestA = -1;
    for (double f = lo; f <= hi; f += 2.0)
    { const double amp = goertzel (x, t0, t1, f); if (amp > bestA) { bestA = amp; bestF = f; } }
    return bestF;
}
double spectralCentroid (const std::vector<float>& x, double t0, double seconds)
{
    const int N = 16384;
    std::vector<std::complex<double>> buf ((size_t) N);
    const int a = (int) (t0 * SR);
    const int len = std::min (N, (int) (seconds * SR));
    for (int i = 0; i < len && a + i < (int) x.size(); ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2 * PI * i / std::max (1, len - 1));
        buf[(size_t) i] = (double) x[(size_t) (a + i)] * w;
    }
    for (int i = 1, j = 0; i < N; ++i)
    {
        int bit = N >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap (buf[(size_t) i], buf[(size_t) j]);
    }
    for (int len2 = 2; len2 <= N; len2 <<= 1)
        for (int i = 0; i < N; i += len2)
            for (int k = 0; k < len2 / 2; ++k)
            {
                const auto w = std::exp (std::complex<double> (0, -2 * PI * k / len2));
                const auto u = buf[(size_t) (i + k)];
                const auto v = buf[(size_t) (i + k + len2 / 2)] * w;
                buf[(size_t) (i + k)] = u + v;
                buf[(size_t) (i + k + len2 / 2)] = u - v;
            }
    double num = 0, den = 0;
    for (int k = 1; k < N / 2; ++k)
    {
        const double f = k * SR / N;
        if (f < 50.0 || f > 12000.0) continue;
        const double mag = std::abs (buf[(size_t) k]);
        num += f * mag; den += mag;
    }
    return den > 0 ? num / den : 0;
}

// Fraction of spectral power above 1500 Hz in the attack. The
// magnitude-weighted centroid is dominated by the fundamental and
// barely moves; the HF ratio is the sensitive brightness measure.
double hfRatio (const std::vector<float>& x, double seconds)
{
    const int N = 16384;
    std::vector<std::complex<double>> buf ((size_t) N);
    const int len = std::min (N, (int) (seconds * SR));
    for (int i = 0; i < len && i < (int) x.size(); ++i)
        buf[(size_t) i] = (double) x[(size_t) i];
    for (int i = 1, j = 0; i < N; ++i)
    {
        int bit = N >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap (buf[(size_t) i], buf[(size_t) j]);
    }
    for (int len2 = 2; len2 <= N; len2 <<= 1)
        for (int i = 0; i < N; i += len2)
            for (int k = 0; k < len2 / 2; ++k)
            {
                const auto w = std::exp (std::complex<double> (0, -2 * PI * k / len2));
                const auto u = buf[(size_t) (i + k)];
                const auto v = buf[(size_t) (i + k + len2 / 2)] * w;
                buf[(size_t) (i + k)] = u + v;
                buf[(size_t) (i + k + len2 / 2)] = u - v;
            }
    double hi = 0, tot = 0;
    for (int k = 1; k < N / 2; ++k)
    {
        const double f = k * SR / N;
        if (f < 50.0 || f > 12000.0) continue;
        const double power = std::norm (buf[(size_t) k]);
        tot += power;
        if (f > 1500.0) hi += power;
    }
    return tot > 0 ? hi / tot : 0;
}
Audio renderProc (P& p, double seconds, const juce::MidiBuffer& firstMidi = {})
{
    const int bs = 512;
    const int total = (int) std::lround (seconds * SR);
    Audio a; a.l.assign ((size_t) total, 0.0f); a.r.assign ((size_t) total, 0.0f);
    bool first = true;
    for (int pos = 0; pos < total; pos += bs)
    {
        const int len = std::min (bs, total - pos);
        juce::AudioBuffer<float> buf (2, len);
        juce::MidiBuffer midi = first ? firstMidi : juce::MidiBuffer {};
        first = false;
        p.processBlock (buf, midi);
        for (int n = 0; n < len; ++n)
        { a.l[(size_t) (pos + n)] = buf.getSample (0, n); a.r[(size_t) (pos + n)] = buf.getSample (1, n); }
    }
    for (float s : a.l) { if (! std::isfinite (s)) a.finite = false; a.peak = std::max (a.peak, (double) std::abs (s)); }
    return a;
}
void settle (P& p) { renderProc (p, 0.05); }
keisoplug::ModalParams baseParams (int model)
{
    keisoplug::ModalParams p; p.model = model; return p;
}
} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    // --- Factory preset count: 40 (SPEC.md section 5) ---
    {
        P p;
        int count = 0;
        if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (p.getValueTreeState().getParameter (P::presetParameterID))) count = choice->choices.size();
        check (count == 40, "factory presets == 40");
        check (p.acceptsMidi(), "instrument accepts MIDI");
    }
    // --- Silence without MIDI; a note sounds, finite, bounded ---
    {
        P p; p.prepareToPlay (SR, 512);
        auto silent = renderProc (p, 0.2);
        check (silent.finite && silent.peak < 1.0e-6, "no MIDI -> silence");
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 110), 0);
        auto a = renderProc (p, 0.5, midi);
        info ("single note peak", a.peak);
        check (a.finite && a.peak > 0.05 && a.peak < 1.5, "MIDI note sounds, finite, bounded peak");
        check (p.getActiveVoiceCount() >= 1, "voice is active after note-on");
    }
    // --- Snapshot round-trip; Output excluded ---
    {
        P p; p.prepareToPlay (SR, 512);
        setParam (p, P::malletParameterID, 33.0f);
        setParam (p, P::outputParameterID, -6.0f);
        auto snap = p.captureParameterSnapshot();
        setParam (p, P::malletParameterID, 77.0f);
        setParam (p, P::outputParameterID, 3.0f);
        p.applyParameterSnapshot (snap);
        check (std::abs (getParam (p, P::malletParameterID) - 33.0f) < 0.01f, "snapshot round-trip restores values");
        check (std::abs (getParam (p, P::outputParameterID) - 3.0f) < 0.01f, "snapshot excludes Output");
    }
    // --- A/B: copy A to B, switch slots ---
    {
        P p; p.prepareToPlay (SR, 512);
        setParam (p, P::malletParameterID, 25.0f);
        p.copyABSlotAToB();
        check (p.getABSlot (1).initialised, "A/B copy initialises slot B");
        setParam (p, P::malletParameterID, 60.0f);
        p.setActiveABSlot (1);
        check (std::abs (getParam (p, P::malletParameterID) - 25.0f) < 0.01f, "switching to B restores the copied values");
        p.setActiveABSlot (0);
        check (std::abs (getParam (p, P::malletParameterID) - 60.0f) < 0.01f, "switching back to A restores A's edits");
    }
    // --- User preset file round-trip ---
    {
        P p; p.prepareToPlay (SR, 512);
        const juce::String name = "ReviModal Self Test";
        keisoplug::deleteUserPreset (name);
        setParam (p, P::malletParameterID, 42.0f);
        check (p.saveUserPreset (name), "user preset save");
        check (p.userPresetExists (name), "user preset exists after save");
        setParam (p, P::malletParameterID, 5.0f);
        check (p.loadUserPreset (name) && std::abs (getParam (p, P::malletParameterID) - 42.0f) < 0.01f, "user preset load restores values");
        check (p.deleteUserPreset (name), "user preset delete");
    }
    // --- State save / restore round-trip ---
    {
        P p; p.prepareToPlay (SR, 512);
        setParam (p, P::malletParameterID, 33.0f);
        setParam (p, P::modelParameterID, 2.0f);
        juce::MemoryBlock state; p.getStateInformation (state);
        setParam (p, P::malletParameterID, 80.0f);
        setParam (p, P::modelParameterID, 5.0f);
        p.setStateInformation (state.getData(), (int) state.getSize());
        check (std::abs (getParam (p, P::malletParameterID) - 33.0f) < 0.01f
               && (int) getParam (p, P::modelParameterID) == 2,
               "state save/restore round-trip");
    }
    // === PLUGIN-SPECIFIC DSP TESTS (SPEC.md section 9) ===
    // --- Fundamental frequency per model family ---
    for (int model : { 0, 2, 7 })
    {
        keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
        auto params = baseParams (model); params.noise = 0; params.pickup = 0;
        settleDSP (dsp, params);
        dsp.noteOn (60, 0.85f, params);
        auto a = renderDSP (dsp, params, 1.0);
        const double f = peakFreqNear (a.l, 0.1, 0.9, 210.0, 320.0);
        info ((juce::String ("model ") + keisoplug::PluginDSP::getModelName (model) + " peak freq").toRawUTF8(), f);
        check (std::abs (f - 261.63) / 261.63 < 0.03,
               (juce::String ("fundamental freq at C4: ") + keisoplug::PluginDSP::getModelName (model)).toRawUTF8());
    }
    // --- Fundamental T60 (tine table value 7.0 s at C4) ---
    {
        keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
        auto params = baseParams (0); params.noise = 0; params.pickup = 0; params.body = 0;
        settleDSP (dsp, params);
        dsp.noteOn (60, 0.85f, params);
        auto a = renderDSP (dsp, params, 4.2);
        const double a1 = goertzel (a.l, 0.5, 1.5, 261.63);
        const double a2 = goertzel (a.l, 3.0, 4.0, 261.63);
        const double t60 = 6.9078 * 2.5 / std::log (a1 / a2);
        info ("tine fundamental T60 estimate (table 7.0)", t60);
        check (t60 > 4.5 && t60 < 11.0, "fundamental T60 matches table within tolerance");
    }
    // --- Low register (v1.0.2): high modes tamed below C4,
    // fundamental kept long and lifted ---
    {
        // High-mode (ratio >= 4) energy share in the attack,
        // tine model, same strike at C2 and C4.
        const float ratios[] = { 1.0f, 2.0f, 3.01f, 4.16f, 6.27f, 9.40f, 13.90f, 19.70f };
        double share[2] = { 0, 0 };
        double highLevel[2] = { 0, 0 };
        for (int i = 0; i < 2; ++i)
        {
            const int note = i == 0 ? 36 : 60;   // C2, C4
            const double f0 = 440.0 * std::pow (2.0, (note - 69) / 12.0);
            keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
            auto params = baseParams (0);
            params.noise = 0; params.pickup = 0; params.body = 0;
            settleDSP (dsp, params);
            dsp.noteOn (note, 0.85f, params);
            auto a = renderDSP (dsp, params, 0.4);
            double total = 0, high = 0;
            for (float ratio : ratios)
            {
                const double amp = goertzel (a.l, 0.01, 0.11, f0 * ratio);
                total += amp * amp;
                if (ratio >= 4.0f) high += amp * amp;
            }
            share[i] = total > 0 ? high / total : 0;
            highLevel[i] = std::sqrt (high);
        }
        info ("tine high-mode energy share C2", share[0]);
        info ("tine high-mode energy share C4", share[1]);
        info ("tine high-mode level C2/C4", highLevel[0] / highLevel[1]);
        // The share also moves with the fundamental taper and
        // the slower low decay, so it gets a loose bound; the
        // excitation corner keeps it in the same few-percent
        // range as C4 instead of dominating the tone.
        // Second pass: the fundamental itself is tapered more,
        // so the share rises even though the absolute high-mode
        // level is unchanged; bound is loosened accordingly.
        // v1.0.4: the inharmonic high modes were deliberately
        // raised (integer harmonics cut), so the share is a
        // few percent higher again by design.
        // v1.0.5: excitation corner 1.6x and high-mode T60 1.8x
        // raise the share further (measured ~0.14) - harmonics
        // in the sustain were the point of the change.
        check (share[0] < 0.18 && share[0] < share[1] * 3.0,
               "low register: high-mode share at C2 stays small");
    }
    {
        // High mode (ratio 4.16, table T60 0.35 s) at C2 must
        // still die quickly; the fundamental stays long.
        keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
        auto params = baseParams (0);
        params.noise = 0; params.pickup = 0; params.body = 0;
        settleDSP (dsp, params);
        dsp.noteOn (36, 0.85f, params);   // C2, f0 = 65.41 Hz
        auto a = renderDSP (dsp, params, 4.2);
        // Early windows: by 1 s this mode is >100 dB down and
        // the measurement would only see spectral leakage.
        const double h1 = goertzel (a.l, 0.02, 0.12, 65.41 * 4.16);
        const double h2 = goertzel (a.l, 0.22, 0.32, 65.41 * 4.16);
        const double highT60 = 6.9078 * 0.2 / std::log (h1 / h2);
        info ("tine ratio-4.16 mode T60 at C2 (table 0.35)", highT60);
        // v1.0.5: high-mode T60 x1.8 by design (measured ~0.74).
        check (highT60 > 0.1 && highT60 < 0.95,
               "low register: high mode T60 at C2 stays short");
        const double f1 = goertzel (a.l, 0.1, 0.9, 65.41);
        const double f2 = goertzel (a.l, 3.1, 3.9, 65.41);
        const double fundT60 = 6.9078 * 3.0 / std::log (f1 / f2);
        info ("tine fundamental T60 at C2", fundT60);
        // Long, but settling sooner than the first pass
        // (10.9 s): the low fundamental sustain was dragging.
        // v1.0.5: slow component 75 % at T60 x1.35 lengthens
        // the measured value again (measured ~10.6 s) - the
        // sustain was decaying too fast in comparison.
        check (fundT60 > 7.0 && fundT60 < 12.0,
               "low register: fundamental T60 at C2 long but settling");
    }
    {
        // Fundamental lift: same strike, C2 fundamental level
        // relative to C4 (both after the attack settles).
        double fund[2] = { 0, 0 };
        for (int i = 0; i < 2; ++i)
        {
            const int note = i == 0 ? 36 : 60;
            const double f0 = 440.0 * std::pow (2.0, (note - 69) / 12.0);
            keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
            auto params = baseParams (0);
            params.noise = 0; params.pickup = 0; params.body = 0;
            settleDSP (dsp, params);
            dsp.noteOn (note, 0.85f, params);
            auto a = renderDSP (dsp, params, 0.6);
            fund[i] = goertzel (a.l, 0.1, 0.5, f0);
        }
        info ("tine fundamental level C2/C4", fund[0] / fund[1]);
        // Present but not excessive: the taper, beating partner
        // and slower decay roughly cancel out.
        check (fund[0] > fund[1] * 0.8 && fund[0] < fund[1] * 1.6,
               "low register: fundamental at C2 present, not excessive");
    }
    {
        // Sub-fundamental energy: with the pickup bark active,
        // energy well below the fundamental (5-40 Hz at C2)
        // must stay a small fraction of the fundamental - the
        // output high-pass removes the envelope wobble.
        keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
        auto params = baseParams (0);   // Stage-like, pickup 40
        params.noise = 0;
        settleDSP (dsp, params);
        dsp.noteOn (36, 0.9f, params);   // C2
        auto a = renderDSP (dsp, params, 1.6);
        const double fundAmp = goertzel (a.l, 0.1, 1.1, 65.41);
        double subEnergy = 0;
        for (double f = 5.0; f <= 40.0; f += 5.0)
        {
            const double amp = goertzel (a.l, 0.1, 1.1, f);
            subEnergy += amp * amp;
        }
        const double subRatio = subEnergy / (fundAmp * fundAmp);
        info ("sub-40Hz energy / fundamental energy at C2", subRatio);
        check (subRatio < 0.02,
               "low register: sub-fundamental energy is small");
        check (a.finite && a.peak < 1.5,
               "low register: single low note peak is bounded");
    }
    {
        // Per-model low taper: at C2 the small instruments
        // (kalimba, music box) must thin out clearly more
        // than the electric piano, relative to their own C4.
        double ratioByModel[8] = {};
        for (int model : { 0, 2, 3, 4, 5, 6, 7 })
        {
            double fund[2] = { 0, 0 };
            for (int i = 0; i < 2; ++i)
            {
                const int note = i == 0 ? 36 : 60;
                const double f0 = 440.0 * std::pow (2.0, (note - 69) / 12.0);
                keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
                auto params = baseParams (model);
                params.noise = 0; params.pickup = 0;
                settleDSP (dsp, params);
                dsp.noteOn (note, 0.85f, params);
                auto a = renderDSP (dsp, params, 0.6);
                fund[i] = goertzel (a.l, 0.1, 0.5, f0);
            }
            ratioByModel[model] = fund[1] > 0 ? fund[0] / fund[1] : 0;
            info ((juce::String ("fundamental C2/C4: ")
                   + keisoplug::PluginDSP::getModelName (model)).toRawUTF8(),
                  ratioByModel[model]);
        }
        check (ratioByModel[4] < ratioByModel[0] * 0.6,
               "low taper: kalimba thins at C2 more than tine");
        check (ratioByModel[5] < ratioByModel[0] * 0.6,
               "low taper: music box thins at C2 more than tine");
        check (ratioByModel[6] < ratioByModel[0] * 0.7,
               "low taper: glockenspiel thins at C2 more than tine");
        check (ratioByModel[2] > ratioByModel[5],
               "low taper: marimba keeps more low fundamental than music box");
        // Second pass absolute bounds (first pass values in
        // brackets): small instruments nearly lose the
        // fundamental at C2, electric piano clearly reduced.
        // v1.0.5: measured ~0.77 after the sustain rebalance
        // (slow component larger, body mode reduced).
        check (ratioByModel[0] < 0.85,
               "low taper: tine C2 fundamental reduced (was 0.91)");
        check (ratioByModel[4] < 0.20,
               "low taper: kalimba C2 fundamental nearly gone (was 0.54)");
        check (ratioByModel[5] < 0.12,
               "low taper: music box C2 fundamental nearly gone (was 0.32)");
        check (ratioByModel[6] < 0.15,
               "low taper: glockenspiel C2 fundamental nearly gone (was 0.45)");
    }
    // --- Mallet hardness raises spectral centroid ---
    {
        double centroid[2] = { 0, 0 };
        for (int i = 0; i < 2; ++i)
        {
            keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
            auto params = baseParams (2); params.noise = 0;
            params.mallet = i == 0 ? 5.0f : 95.0f;
            settleDSP (dsp, params);
            dsp.noteOn (60, 0.8f, params);
            auto a = renderDSP (dsp, params, 0.4);
            centroid[i] = hfRatio (a.l, 0.15);
        }
        info ("HF ratio mallet soft", centroid[0]); info ("HF ratio mallet hard", centroid[1]);
        check (centroid[1] > centroid[0] * 2.0, "harder mallet -> brighter (HF ratio up)");
    }
    // --- Velocity raises spectral centroid ---
    {
        double centroid[2] = { 0, 0 };
        for (int i = 0; i < 2; ++i)
        {
            keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
            auto params = baseParams (0); params.noise = 0; params.pickup = 0;
            settleDSP (dsp, params);
            dsp.noteOn (60, i == 0 ? 0.25f : 1.0f, params);
            auto a = renderDSP (dsp, params, 0.4);
            centroid[i] = hfRatio (a.l, 0.15);
        }
        info ("HF ratio vel low", centroid[0]); info ("HF ratio vel high", centroid[1]);
        check (centroid[1] > centroid[0] * 1.5, "higher velocity -> brighter (HF ratio up)");
    }
    // --- Strike at centre suppresses the even-shape mode ---
    {
        double ratio[2] = { 0, 0 };
        for (int i = 0; i < 2; ++i)
        {
            keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
            auto params = baseParams (2); params.noise = 0; params.mallet = 80;
            params.strike = i == 0 ? 0.0f : 70.0f;
            settleDSP (dsp, params);
            dsp.noteOn (60, 0.85f, params);
            auto a = renderDSP (dsp, params, 0.6);
            ratio[i] = goertzel (a.l, 0.02, 0.4, 261.63 * 3.92)
                     / std::max (1.0e-9, goertzel (a.l, 0.02, 0.4, 261.63));
        }
        info ("mode 3.92 ratio strike centre", ratio[0]);
        info ("mode 3.92 ratio strike off-centre", ratio[1]);
        check (ratio[0] < ratio[1] * 0.35, "centre strike suppresses even-shape mode");
    }
    // --- Note-off damper vs held ---
    {
        double tail[2] = { 0, 0 };
        for (int i = 0; i < 2; ++i)
        {
            keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
            auto params = baseParams (0); params.noise = 0; params.pickup = 0;
            settleDSP (dsp, params);
            dsp.noteOn (60, 0.85f, params);
            renderDSP (dsp, params, 0.3);
            if (i == 1) dsp.noteOff (60, params);
            auto a = renderDSP (dsp, params, 1.0);
            tail[i] = rmsRange (a.l, 0.6, 1.0);
        }
        info ("tail RMS held", tail[0]); info ("tail RMS released", tail[1]);
        check (tail[1] < tail[0] * 0.25, "note-off damper stops the voice");
    }
    // --- Sustain pedal holds, pedal-up releases ---
    {
        keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
        auto params = baseParams (0); params.noise = 0; params.pickup = 0;
        settleDSP (dsp, params);
        dsp.noteOn (60, 0.85f, params);
        renderDSP (dsp, params, 0.2);
        dsp.setPedal (true, params);
        dsp.noteOff (60, params);
        auto held = renderDSP (dsp, params, 0.6);
        const double heldRms = rmsRange (held.l, 0.3, 0.6);
        dsp.setPedal (false, params);
        auto rel = renderDSP (dsp, params, 1.0);
        const double relRms = rmsRange (rel.l, 0.6, 1.0);
        info ("pedal held RMS", heldRms); info ("pedal released RMS", relRms);
        check (heldRms > 0.01 && relRms < heldRms * 0.25, "CC64 pedal holds then releases");
    }
    // --- Same-note re-strike: old voice fades, one voice remains ---
    {
        keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
        auto params = baseParams (0); params.noise = 0; params.pickup = 0;
        settleDSP (dsp, params);
        dsp.noteOn (60, 0.85f, params);
        renderDSP (dsp, params, 0.3);
        dsp.noteOn (60, 0.85f, params);
        auto a = renderDSP (dsp, params, 0.2);
        double maxDiff = 0;
        for (size_t i = 1; i < a.l.size(); ++i)
            maxDiff = std::max (maxDiff, (double) std::abs (a.l[i] - a.l[i - 1]));
        info ("re-strike max sample diff", maxDiff);
        check (dsp.getActiveVoiceCount() == 1, "re-strike leaves one voice");
        check (dsp.getPeakVoiceCount() == 2, "peak counts the fading re-struck voice too");
        check (a.finite && maxDiff < 0.25, "re-strike has no click step");
    }
    // --- Same-note re-strike, weak over strong (v1.0.6): the
    // old voice must survive a softer re-strike instead of
    // being faded away in ~7 ms, which halved the RMS when a
    // strong pedal-held note was re-struck weakly. ---
    {
        keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
        auto params = baseParams (0);
        settleDSP (dsp, params);
        dsp.setPedal (true, params);
        dsp.noteOn (48, 1.0f, params);            // C3, strong
        auto before = renderDSP (dsp, params, 0.5);
        const double rmsBefore = rmsRange (before.l, 0.3, 0.5);
        dsp.noteOn (48, 0.3f, params);            // same note, weak
        auto after = renderDSP (dsp, params, 0.3);
        const double rmsAfter = rmsRange (after.l, 0.05, 0.25);
        double maxDiff = 0;
        for (size_t i = 1; i < after.l.size(); ++i)
            maxDiff = std::max (maxDiff, (double) std::abs (after.l[i] - after.l[i - 1]));
        info ("weak re-strike RMS before", rmsBefore);
        info ("weak re-strike RMS after", rmsAfter);
        info ("weak re-strike RMS ratio after/before", rmsAfter / rmsBefore);
        info ("weak re-strike max sample diff", maxDiff);
        check (dsp.getActiveVoiceCount() == 2,
               "weak re-strike keeps the strong old voice");
        check (rmsAfter > rmsBefore * 0.8,
               "weak re-strike does not drop the sustain level");
        check (after.finite && maxDiff < 0.25,
               "weak re-strike overlap has no click step");
        check (dsp.getVoiceStealCount() == 0,
               "weak re-strike causes no voice steal");
        // Phase sweep: the same weak re-strike at ten sustain
        // timings (the fundamental period at C3 is ~7.6 ms, so
        // this covers every relative phase). Phase-aligned
        // modes must never cancel into a level drop.
        double minRatio = 1.0e9;
        for (int step = 0; step < 10; ++step)
        {
            keisoplug::PluginDSP sweep; sweep.prepare (SR, 512);
            settleDSP (sweep, params);
            sweep.setPedal (true, params);
            sweep.noteOn (48, 1.0f, params);
            auto pre = renderDSP (sweep, params, 0.30 + step * 0.01);
            const double preRms = rmsRange (pre.l, (double) pre.l.size() / SR - 0.1,
                                            (double) pre.l.size() / SR);
            sweep.noteOn (48, 0.3f, params);
            auto post = renderDSP (sweep, params, 0.3);
            minRatio = std::min (minRatio, rmsRange (post.l, 0.05, 0.25) / preRms);
        }
        info ("weak re-strike phase-sweep min RMS ratio", minRatio);
        check (minRatio > 0.85,
               "weak re-strike never phase-cancels (10 timings)");
    }
    // --- Same-note re-strike, strong over weak (v1.0.6): the
    // old voice fades over ~40 ms (not ~7 ms), so it is still
    // present shortly after the re-strike and gone later. ---
    {
        keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
        auto params = baseParams (0); params.noise = 0; params.pickup = 0;
        settleDSP (dsp, params);
        dsp.noteOn (60, 0.3f, params);
        renderDSP (dsp, params, 0.3);
        dsp.noteOn (60, 1.0f, params);
        renderDSP (dsp, params, 0.025);
        check (dsp.getActiveVoiceCount() == 2,
               "strong re-strike: old voice still fading at 25 ms");
        renderDSP (dsp, params, 0.2);
        check (dsp.getActiveVoiceCount() == 1,
               "strong re-strike: old voice gone after the fade");
    }
    // --- Same-note accumulation cap (v1.0.6): a descending
    // velocity staircase under the pedal keeps old voices, but
    // same-note voices must not pile up without bound. ---
    {
        keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
        auto params = baseParams (0);
        settleDSP (dsp, params);
        dsp.setPedal (true, params);
        // Rapid descending velocities: each new strike is
        // weaker than the still-fresh old voices, so they are
        // kept - until the cap fades the quietest excess.
        bool capped = true;
        for (float vel : { 1.0f, 0.8f, 0.64f, 0.51f, 0.41f, 0.33f, 0.26f, 0.21f })
        {
            dsp.noteOn (48, vel, params);
            renderDSP (dsp, params, 0.03);
            // 4 kept/new plus at most one excess voice still
            // in its 40 ms fade.
            if (dsp.getActiveVoiceCount() > 5) capped = false;
        }
        renderDSP (dsp, params, 0.15);
        info ("descending staircase same-note voices",
              (double) dsp.getActiveVoiceCount());
        info ("descending staircase peak voices",
              (double) dsp.getPeakVoiceCount());
        check (dsp.getPeakVoiceCount() >= 4,
               "descending staircase really stacks kept voices");
        check (capped && dsp.getActiveVoiceCount() <= 4,
               "same-note voices cap at 4 under the pedal");
        check (dsp.getVoiceStealCount() == 0,
               "same-note cap causes no voice steal");
    }
    // --- Release-tail acceleration (v1.0.6): music box has a
    // very weak damper, so re-striking used to stack tails
    // (16 hits at 250 ms intervals peaked at 14 voices). The
    // old tail now decays faster on each re-strike. ---
    {
        keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
        auto params = baseParams (5);   // Music Box
        settleDSP (dsp, params);
        for (int hit = 0; hit < 16; ++hit)
        {
            dsp.noteOn (60, 0.85f, params);
            renderDSP (dsp, params, 0.125);
            dsp.noteOff (60, params);
            renderDSP (dsp, params, 0.125);
        }
        info ("music box same-note peak voices (16 hits)",
              (double) dsp.getPeakVoiceCount());
        check (dsp.getPeakVoiceCount() <= 6,
               "release tails are accelerated on re-strike (peak <= 6)");
        check (dsp.getVoiceStealCount() == 0,
               "tail acceleration causes no voice steal");
    }
    // --- Voice stealing caps at 32 ---
    {
        keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
        auto params = baseParams (7); params.noise = 0;
        settleDSP (dsp, params);
        for (int n = 0; n < 40; ++n) dsp.noteOn (30 + n, 0.8f, params);
        auto a = renderDSP (dsp, params, 0.2);
        check (dsp.getActiveVoiceCount() == 32, "40 notes -> 32 voices (stealing)");
        check (a.finite, "32-voice render is finite");
        // Voice diagnostics (v1.0.6): peak pins at the cap and
        // every note past it counts as a steal; reset clears
        // steals and restarts the peak from the current count.
        check (dsp.getPeakVoiceCount() == 32, "peak voice count pins at 32");
        check (dsp.getVoiceStealCount() == 8, "40 notes -> 8 steals counted");
        dsp.resetVoiceDiagnostics();
        check (dsp.getVoiceStealCount() == 0 && dsp.getPeakVoiceCount() == 32,
               "diagnostics reset clears steals, peak restarts at current");
    }
    // --- Pickup bark: harmonics up on EP, no effect on marimba ---
    {
        double harm[2] = { 0, 0 };
        for (int i = 0; i < 2; ++i)
        {
            keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
            auto params = baseParams (0); params.noise = 0;
            params.pickup = i == 0 ? 0.0f : 100.0f;
            settleDSP (dsp, params);
            dsp.noteOn (60, 1.0f, params);
            auto a = renderDSP (dsp, params, 0.5);
            const double fund = goertzel (a.l, 0.02, 0.4, 261.63);
            double h = 0;
            for (int k = 2; k <= 10; ++k)
            { const double g = goertzel (a.l, 0.02, 0.4, 261.63 * k); h += g * g; }
            harm[i] = h / std::max (1.0e-12, fund * fund);
        }
        info ("harmonic ratio pickup 0", harm[0]); info ("harmonic ratio pickup 100", harm[1]);
        check (harm[1] > harm[0] * 1.5, "pickup bark adds harmonics (tine)");
        double rmsM[2] = { 0, 0 };
        for (int i = 0; i < 2; ++i)
        {
            keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
            auto params = baseParams (2); params.noise = 0;
            params.pickup = i == 0 ? 0.0f : 100.0f;
            settleDSP (dsp, params);
            dsp.noteOn (60, 1.0f, params);
            auto a = renderDSP (dsp, params, 0.5);
            rmsM[i] = rmsRange (a.l, 0.0, 0.5);
        }
        check (std::abs (rmsM[0] - rmsM[1]) < 1.0e-6, "pickup has no effect on marimba");
    }
    // --- Decay / Damping / Body / Noise / Vel Sens directions ---
    {
        auto tailRms = [] (keisoplug::ModalParams params, int model)
        {
            keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
            params.model = model; params.noise = 0; params.pickup = 0;
            settleDSP (dsp, params);
            dsp.noteOn (60, 0.85f, params);
            auto a = renderDSP (dsp, params, 1.4);
            return rmsRange (a.l, 0.9, 1.3);
        };
        auto pShort = baseParams (2); pShort.decayPct = 25;
        auto pLong = baseParams (2); pLong.decayPct = 200;
        check (tailRms (pLong, 2) > tailRms (pShort, 2) * 2.0, "Decay knob stretches the tail");

        double cent[2] = { 0, 0 };
        for (int i = 0; i < 2; ++i)
        {
            keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
            auto params = baseParams (6); params.noise = 0;
            params.damping = i == 0 ? 0.0f : 100.0f;
            settleDSP (dsp, params);
            dsp.noteOn (72, 0.85f, params);
            auto a = renderDSP (dsp, params, 1.2);
            cent[i] = spectralCentroid (a.l, 0.5, 0.34);
        }
        info ("tail centroid damping 0", cent[0]); info ("tail centroid damping 100", cent[1]);
        check (cent[1] < cent[0] * 0.85, "Damping darkens the tail");

        double fund[2] = { 0, 0 };
        for (int i = 0; i < 2; ++i)
        {
            keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
            auto params = baseParams (2); params.noise = 0;
            params.body = i == 0 ? 0.0f : 100.0f;
            settleDSP (dsp, params);
            dsp.noteOn (60, 0.85f, params);
            auto a = renderDSP (dsp, params, 0.8);
            fund[i] = goertzel (a.l, 0.1, 0.7, 261.63);
        }
        check (fund[1] > fund[0] * 1.15, "Body supports the fundamental");

        double early[2] = { 0, 0 };
        for (int i = 0; i < 2; ++i)
        {
            keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
            auto params = baseParams (4);
            params.noise = i == 0 ? 0.0f : 100.0f;
            params.protoContactLevelDb = 0.0f;
            params.protoContactAttackMs = 0.1f; // isolate from the 8 ms rise
            params.protoToneAttackMs = 0.1f;
            settleDSP (dsp, params);
            dsp.noteOn (72, 0.85f, params);
            auto a = renderDSP (dsp, params, 0.2);
            early[i] = rmsRange (a.l, 0.0, 0.02);
        }
        info ("early RMS noise 0", early[0]); info ("early RMS noise 100", early[1]);
        check (early[1] > early[0] * 1.05, "Noise adds contact attack");

        // --- Attack shape (v1.0.4): contact modes + cosine-leaning
        // phases, with the 8 ms raised-cosine rise (prototype
        // defaults) that listening checks preferred over the
        // near-instant rise. Stage 73 values, C2: the envelope
        // must rise into the peak within the first ~10 ms (no
        // late fundamental swell at ~14 ms, no double attack)
        // and start click-free.
        {
            keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
            keisoplug::ModalParams params;
            params.model = 0; params.mallet = 58; params.strike = 28;
            params.noise = 12.5f; params.decayPct = 105; params.damping = 46;
            params.body = 48; params.damper = 62; params.pickup = 50;
            params.width = 52; params.velSens = 72;
            settleDSP (dsp, params);
            dsp.noteOn (36, 0.8f, params);
            auto a = renderDSP (dsp, params, 0.1);
            double bin[10], peakBin = 0;
            for (int b = 0; b < 10; ++b)
            {
                bin[b] = rmsRange (a.l, b * 0.002, (b + 1) * 0.002);
                peakBin = std::max (peakBin, bin[b]);
                info ("attack bin RMS", bin[b]);
            }
            int peakIdx = 0;
            for (int b = 0; b < 10; ++b) if (bin[b] == peakBin) peakIdx = b;
            check (peakIdx <= 5,
                   "Attack peak arrives within ~12 ms (no late swell)");
            check (bin[0] < peakBin,
                   "Attack rises over ~8 ms (not instant)");
            check (std::abs (a.l[0]) < 0.01, "Attack fade: no first-sample click");
        }

        // Contact modes are pitch-unrelated resonances: the
        // Noise 100 - Noise 0 difference (same seed) must carry
        // energy near the lowest contact frequency, and Noise = 0
        // must remove it entirely.
        {
            std::vector<float> diff;
            for (int i = 0; i < 2; ++i)
            {
                keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
                auto params = baseParams (0);
                params.noise = i == 0 ? 0.0f : 100.0f; params.pickup = 0;
                params.protoContactLevelDb = 0.0f;
                params.protoContactAttackMs = 0.1f;
                params.protoToneAttackMs = 0.1f;
                settleDSP (dsp, params);
                dsp.noteOn (60, 0.85f, params);
                auto a = renderDSP (dsp, params, 0.2);
                if (i == 0) diff = a.l;
                else for (size_t n = 0; n < diff.size(); ++n) diff[n] = a.l[n] - diff[n];
            }
            // The lowest contact mode sits near 1.18 kHz scaled
            // by hardness/pitch and per-strike jitter, so scan
            // the neighbourhood instead of one exact frequency.
            double contactAmp = 0;
            for (double f = 1000.0; f <= 1500.0; f += 10.0)
                contactAmp = std::max (contactAmp, goertzel (diff, 0.0, 0.05, f));
            info ("contact-mode amplitude near 1.18 kHz", contactAmp);
            check (contactAmp > 0.002, "Contact modes ring at material frequencies");
            check (rmsRange (diff, 0.15, 0.2) < rmsRange (diff, 0.0, 0.02) * 0.2,
                   "Contact modes decay away (short-lived)");
        }

        // --- Prototype parameters (v1.0.4, temporary) ---
        {
            // Contact Level -40 dB: the contact bundle nearly
            // vanishes (difference vs Noise = 0 collapses).
            double contactRms[2] = { 0, 0 };
            for (int i = 0; i < 2; ++i)
            {
                std::vector<float> diff;
                for (int k = 0; k < 2; ++k)
                {
                    keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
                    auto params = baseParams (0);
                    params.noise = k == 0 ? 0.0f : 100.0f; params.pickup = 0;
                    params.protoContactLevelDb = i == 0 ? 0.0f : -40.0f;
                    settleDSP (dsp, params);
                    dsp.noteOn (60, 0.85f, params);
                    auto a = renderDSP (dsp, params, 0.1);
                    if (k == 0) diff = a.l;
                    else for (size_t n = 0; n < diff.size(); ++n) diff[n] = a.l[n] - diff[n];
                }
                contactRms[i] = rmsRange (diff, 0.0, 0.05);
            }
            info ("contact RMS level 0 dB", contactRms[0]);
            info ("contact RMS level -40 dB", contactRms[1]);
            check (contactRms[1] < contactRms[0] * 0.05,
                   "Proto Contact Level -40 dB nearly mutes the strike");

            // Tone Attack: 20 ms rise is much quieter in the
            // first 4 ms than a 0.1 ms rise.
            double earlyTone[2] = { 0, 0 };
            for (int i = 0; i < 2; ++i)
            {
                keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
                auto params = baseParams (0); params.noise = 0;
                params.protoToneAttackMs = i == 0 ? 0.1f : 20.0f;
                settleDSP (dsp, params);
                dsp.noteOn (60, 0.85f, params);
                auto a = renderDSP (dsp, params, 0.1);
                earlyTone[i] = rmsRange (a.l, 0.0, 0.004);
            }
            check (earlyTone[1] < earlyTone[0] * 0.5,
                   "Proto Tone Attack slows the tone rise");

            // Contact Attack likewise, on the contact difference.
            double earlyContact[2] = { 0, 0 };
            for (int i = 0; i < 2; ++i)
            {
                std::vector<float> diff;
                for (int k = 0; k < 2; ++k)
                {
                    keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
                    auto params = baseParams (0);
                    params.noise = k == 0 ? 0.0f : 100.0f; params.pickup = 0;
                    params.protoContactLevelDb = 0.0f;
                    params.protoContactAttackMs = i == 0 ? 0.1f : 20.0f;
                    settleDSP (dsp, params);
                    dsp.noteOn (60, 0.85f, params);
                    auto a = renderDSP (dsp, params, 0.1);
                    if (k == 0) diff = a.l;
                    else for (size_t n = 0; n < diff.size(); ++n) diff[n] = a.l[n] - diff[n];
                }
                earlyContact[i] = rmsRange (diff, 0.0, 0.004);
            }
            check (earlyContact[1] < earlyContact[0] * 0.5,
                   "Proto Contact Attack slows the strike rise");

            // Tone Level -12 dB scales the ring down.
            double toneRms[2] = { 0, 0 };
            for (int i = 0; i < 2; ++i)
            {
                keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
                auto params = baseParams (0); params.noise = 0; params.pickup = 0;
                params.protoToneLevelDb = i == 0 ? 0.0f : -12.0f;
                settleDSP (dsp, params);
                dsp.noteOn (60, 0.85f, params);
                auto a = renderDSP (dsp, params, 0.5);
                toneRms[i] = rmsRange (a.l, 0.05, 0.5);
            }
            check (toneRms[1] > toneRms[0] * 0.18 && toneRms[1] < toneRms[0] * 0.35,
                   "Proto Tone Level -12 dB scales the ring");

            // Prototype parameters stay out of snapshots and the
            // preset-modified comparison, like Output.
            P proc;
            setParam (proc, P::protoContactLevelParameterID, -20.0f);
            auto snap = proc.captureParameterSnapshot();
            setParam (proc, P::protoContactLevelParameterID, -5.0f);
            proc.applyParameterSnapshot (snap);
            check (std::abs (getParam (proc, P::protoContactLevelParameterID) + 5.0f) < 0.01f,
                   "Snapshot excludes prototype parameters");
            auto reference = proc.getFactoryPresetReference (0);
            check (proc.currentSettingsMatchReference (reference),
                   "Prototype change alone does not mark preset modified");
        }

        double soft[2] = { 0, 0 };
        for (int i = 0; i < 2; ++i)
        {
            keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
            auto params = baseParams (0); params.noise = 0; params.pickup = 0;
            params.velSens = i == 0 ? 0.0f : 100.0f;
            settleDSP (dsp, params);
            dsp.noteOn (60, 0.2f, params);
            auto a = renderDSP (dsp, params, 0.5);
            soft[i] = rmsRange (a.l, 0.0, 0.5);
        }
        check (soft[1] < soft[0] * 0.6, "Vel Sens makes soft strikes quieter");
    }
    // --- Tremolo depth modulates amplitude ---
    {
        double wins[2][10];
        for (int i = 0; i < 2; ++i)
        {
            keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
            auto params = baseParams (3); params.noise = 0;
            params.tremRate = 4.3f; params.tremDepth = i == 0 ? 0.0f : 100.0f;
            settleDSP (dsp, params);
            dsp.noteOn (60, 0.85f, params);
            auto a = renderDSP (dsp, params, 1.2);
            for (int w = 0; w < 10; ++w) wins[i][w] = rmsRange (a.l, 0.1 + w * 0.1, 0.2 + w * 0.1);
        }
        // Divide out the natural decay (identical in both renders);
        // what remains is the tremolo gain wobble.
        double mean = 0; double ratio[10];
        for (int w = 0; w < 10; ++w) { ratio[w] = wins[1][w] / std::max (1.0e-9, wins[0][w]); mean += ratio[w] / 10; }
        double var = 0; for (double r : ratio) var += (r - mean) * (r - mean) / 10;
        const double cv = std::sqrt (var) / std::max (1.0e-9, mean);
        info ("tremolo detrended CV depth 100", cv);
        check (cv > 0.08, "tremolo depth modulates amplitude");
    }
    // --- Width: pitch-based stereo placement ---
    {
        auto panRatio = [] (int note, float width)
        {
            keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
            auto params = baseParams (0); params.noise = 0; params.pickup = 0;
            params.width = width;
            settleDSP (dsp, params);
            dsp.noteOn (note, 0.85f, params);
            auto a = renderDSP (dsp, params, 0.5);
            return rmsRange (a.l, 0.0, 0.5) / std::max (1.0e-9, rmsRange (a.r, 0.0, 0.5));
        };
        check (panRatio (36, 100.0f) > 1.3, "Width: low note leans left");
        check (panRatio (84, 100.0f) < 0.77, "Width: high note leans right");
        const double centre = panRatio (60, 0.0f);
        check (centre > 0.95 && centre < 1.05, "Width 0 is centred");
    }
    // --- Pitch bend +2 semitones ---
    {
        keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
        auto params = baseParams (0); params.noise = 0; params.pickup = 0;
        dsp.setPitchBendSemitones (2.0f);
        settleDSP (dsp, params);
        dsp.noteOn (60, 0.85f, params);
        auto a = renderDSP (dsp, params, 0.8);
        const double atD = goertzel (a.l, 0.1, 0.7, 293.66);
        const double atC = goertzel (a.l, 0.1, 0.7, 261.63);
        check (atD > atC * 1.5, "pitch bend +2 st shifts the fundamental");
    }
    // --- Parameter extremes stay finite; sample rates ---
    for (int extreme = 0; extreme < 2; ++extreme)
    {
        keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
        keisoplug::ModalParams params;
        params.model = extreme == 0 ? 0 : 7;
        params.mallet = params.strike = params.noise = params.damping = extreme == 0 ? 0.0f : 100.0f;
        params.body = params.damper = params.pickup = params.tremDepth = params.width = params.velSens = extreme == 0 ? 0.0f : 100.0f;
        params.decayPct = extreme == 0 ? 25.0f : 200.0f;
        params.tremRate = extreme == 0 ? 0.1f : 10.0f;
        settleDSP (dsp, params);
        for (int n = 24; n <= 96; n += 12) dsp.noteOn (n, 1.0f, params);
        auto a = renderDSP (dsp, params, 1.0);
        info (extreme == 0 ? "peak all-min" : "peak all-max", a.peak);
        check (a.finite && a.peak < 4.0, extreme == 0 ? "all-min parameters finite" : "all-max parameters finite");
    }
    for (double sr : { 44100.0, 96000.0, 192000.0 })
    {
        keisoplug::PluginDSP dsp; dsp.prepare (sr, 512);
        auto params = baseParams (6); params.noise = 0;
        std::vector<float> l (512), r (512);
        dsp.noteOn (108, 0.9f, params);
        bool finite = true; double peak = 0;
        for (int b = 0; b < 40; ++b)
        {
            dsp.render (l.data(), r.data(), 512, params);
            for (float s : l) { if (! std::isfinite (s)) finite = false; peak = std::max (peak, (double) std::abs (s)); }
        }
        check (finite && peak > 0.0,
               (juce::String ("sample rate ") + juce::String ((int) sr) + " finite, high note sounds").toRawUTF8());
    }
    // --- 32-voice CPU load (heaviest model: tubular bell) ---
    {
        keisoplug::PluginDSP dsp; dsp.prepare (SR, 512);
        auto params = baseParams (7);
        settleDSP (dsp, params);
        for (int n = 0; n < 32; ++n) dsp.noteOn (36 + n * 2, 0.9f, params);
        const auto t0 = std::chrono::steady_clock::now();
        auto a = renderDSP (dsp, params, 2.0);
        const double elapsed = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        const double pct = elapsed / 2.0 * 100.0;
        info ("32 voices CPU % of one core (2 s render)", pct);
        check (a.finite && pct < 50.0, "32-voice CPU load is modest");
    }
    // --- Every factory preset sets every parameter except Output ---
    {
        P p; p.prepareToPlay (SR, 512);
        std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
        auto* editor = static_cast<ReviModalAudioProcessorEditor*> (ed.get());
        settle (p);
        const int expectedModel[40] = { 0,0,0,0,0,0,0,0,0,0,0,1,1,1,1,1,1,1,1,1,0,
                                        2,2,2,2,3,3,3,4,4,4,5,5,5,6,6,6,7,7,7 };
        const char* ids[] = { P::malletParameterID, P::strikeParameterID, P::noiseParameterID,
                              P::decayParameterID, P::dampingParameterID, P::bodyParameterID,
                              P::damperParameterID, P::pickupParameterID, P::tremRateParameterID,
                              P::tremDepthParameterID, P::widthParameterID, P::velSensParameterID };
        const float sentinels[] = { 3, 97, 91, 37, 3, 97, 3, 97, 9.7f, 37, 3, 3 };
        bool allOk = true;
        for (int i = 0; i < 40; ++i)
        {
            for (int k = 0; k < 12; ++k) setParam (p, ids[k], sentinels[k]);
            setParam (p, P::modelParameterID, (float) ((expectedModel[i] + 3) % 8));
            setParam (p, P::outputParameterID, -5.0f);
            editor->applyPresetMenuChoice (i + 1);
            settle (p);
            if ((int) getParam (p, P::modelParameterID) != expectedModel[i]) allOk = false;
            for (int k = 0; k < 12; ++k)
                if (std::abs (getParam (p, ids[k]) - sentinels[k]) < 0.01f) allOk = false;
            if (std::abs (getParam (p, P::outputParameterID) + 5.0f) > 0.01f) allOk = false;
        }
        check (allOk, "all 40 presets set every parameter (Output untouched)");
        // v1.0.1: every factory preset's Noise is at the halved
        // level (old presets exactly half their v1.0.0 value, new
        // ones in the same range): all within 6..18.
        bool noiseOk = true;
        for (int i = 0; i < 40; ++i)
        {
            editor->applyPresetMenuChoice (i + 1);
            settle (p);
            const float n = getParam (p, P::noiseParameterID);
            if (n < 6.0f - 0.01f || n > 18.0f + 0.01f)
                noiseOk = false;
        }
        check (noiseOk, "all 40 presets have halved-level Noise (6..18, v1.0.1)");
    }
    // --- Editor sequences: preset re-selection, menu open/dismiss ---
    {
        P p; p.prepareToPlay (SR, 512);
        std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
        auto* editor = static_cast<ReviModalAudioProcessorEditor*> (ed.get());
        settle (p);
        editor->applyPresetMenuChoice (3);   // 003 Bark Stage (Mallet 78)
        settle (p);
        check (std::abs (getParam (p, P::malletParameterID) - 78.0f) < 0.05f,
               "editor: menu choice applies Bark Stage");
        setParam (p, P::malletParameterID, 11.0f);   // user edit afterwards
        editor->applyPresetMenuChoice (3);   // re-select the SAME preset
        settle (p);
        check (std::abs (getParam (p, P::malletParameterID) - 78.0f) < 0.05f,
               "editor: re-selecting the current preset re-applies it");
        setParam (p, P::malletParameterID, 11.0f);
        editor->applyPresetMenuChoice (1);   // a different preset
        settle (p);
        check (std::abs (getParam (p, P::malletParameterID) - 50.0f) < 0.05f,
               "editor: choosing a different preset applies it");
    }
    {
        P p; p.prepareToPlay (SR, 512);
        std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
        auto* editor = static_cast<ReviModalAudioProcessorEditor*> (ed.get());
        settle (p);
        juce::PopupMenu capturedMenu;
        std::function<void (int)> capturedCallback;
        int presenterCalls = 0;
        editor->setPresetMenuPresenter ([&] (juce::PopupMenu menu, std::function<void (int)> cb)
        { ++presenterCalls; capturedMenu = menu; capturedCallback = cb; });
        editor->openPresetMenu();
        editor->openPresetMenu();
        editor->openPresetMenu();
        check (presenterCalls == 3 && editor->getPresetMenuOpenCount() == 3,
               "editor: preset menu opens on every trigger (3 of 3)");
        bool anyTicked = false, tickedIsCurrent = false;
        for (juce::PopupMenu::MenuItemIterator it (capturedMenu, true); it.next();)
            if (it.getItem().isTicked) { anyTicked = true; tickedIsCurrent = it.getItem().itemID == 1; }
        check (anyTicked && tickedIsCurrent, "editor: menu ticks the current preset (001)");
        // v1.0.1: factory presets in category submenus, in menu
        // order (item ids 1..40); Save/Delete at the top level.
        {
            juce::StringArray categories;
            juce::Array<int> factoryIds;
            bool saveDeleteTop = false;
            for (juce::PopupMenu::MenuItemIterator it (capturedMenu, false); it.next();)
            {
                const auto& item = it.getItem();
                if (item.subMenu != nullptr)
                {
                    categories.add (item.text);
                    for (juce::PopupMenu::MenuItemIterator sub (*item.subMenu, false); sub.next();)
                        if (sub.getItem().itemID >= 1 && sub.getItem().itemID <= 40)
                            factoryIds.add (sub.getItem().itemID);
                }
                else if (item.itemID == 9001 || item.itemID == 9002)
                    saveDeleteTop = true;
            }
            const juce::StringArray expectedCategories {
                "E.Piano", "Marimba", "Vibraphone", "Kalimba",
                "Music Box", "Glockenspiel", "Tubular Bell" };
            bool idsOk = factoryIds.size() == 40;
            for (int i = 0; idsOk && i < 40; ++i)
                idsOk = factoryIds[i] == i + 1;
            check (categories == expectedCategories && idsOk && saveDeleteTop,
                   "editor: menu has category submenus, ids 1..40 in order");
        }
        capturedCallback (3);
        settle (p);
        check (std::abs (getParam (p, P::malletParameterID) - 78.0f) < 0.05f,
               "editor: menu callback applies Bark Stage");
        setParam (p, P::malletParameterID, 11.0f);
        editor->openPresetMenu();
        capturedCallback (3);   // re-select via the menu
        settle (p);
        check (std::abs (getParam (p, P::malletParameterID) - 78.0f) < 0.05f,
               "editor: re-selecting via the menu re-applies it");
        const auto snapBeforeDismiss = p.captureParameterSnapshot();
        editor->openPresetMenu();
        capturedCallback (0);   // dismissed without choosing
        settle (p);
        check (p.captureParameterSnapshot() == snapBeforeDismiss,
               "editor: dismissing the menu changes nothing");
        check (editor->getPresetMenuOpenCount() == 5,
               "editor: menu open count keeps rising - no latch");
    }
    // --- Program change: factory (PC0-39) and user (PC40+) ---
    {
        P p; p.prepareToPlay (SR, 512);
        settle (p);
        juce::MidiBuffer pc;
        pc.addEvent (juce::MidiMessage::programChange (1, 2), 0);   // 003 Bark Stage
        renderProc (p, 0.05, pc);
        check ((int) getParam (p, P::presetParameterID) == 2
               && std::abs (getParam (p, P::malletParameterID) - 78.0f) < 0.05f,
               "program change PC2 applies factory preset 003");
        juce::MidiBuffer pc0;
        pc0.addEvent (juce::MidiMessage::programChange (1, 0), 0);   // 001 Stage
        renderProc (p, 0.05, pc0);
        check ((int) getParam (p, P::presetParameterID) == 0
               && std::abs (getParam (p, P::malletParameterID) - 50.0f) < 0.05f,
               "program change PC0 applies factory preset 001");
        juce::MidiBuffer pc39;
        pc39.addEvent (juce::MidiMessage::programChange (1, 39), 0);   // 040 Bright Tubular Bell
        renderProc (p, 0.05, pc39);
        check ((int) getParam (p, P::presetParameterID) == 39
               && (int) getParam (p, P::modelParameterID) == 7,
               "program change PC39 applies factory preset 040");
        const juce::String name = "ReviModal Self Test";
        keisoplug::deleteUserPreset (name);
        setParam (p, P::malletParameterID, 44.0f);
        p.saveUserPreset (name);
        const int idx = p.getUserPresetNames().indexOf (name);
        setParam (p, P::malletParameterID, 9.0f);
        juce::MidiBuffer pcUser;
        pcUser.addEvent (juce::MidiMessage::programChange (1, 40 + idx), 0);
        renderProc (p, 0.05, pcUser);
        check (idx >= 0 && std::abs (getParam (p, P::malletParameterID) - 44.0f) < 0.05f,
               "program change PC40+ applies user preset");
        p.deleteUserPreset (name);
    }
    // --- Modified asterisk (v1.0.2): " *" after the preset name
    // while the settings differ from the loaded preset ---
    {
        P p; p.prepareToPlay (SR, 512);
        std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
        auto* editor = static_cast<ReviModalAudioProcessorEditor*> (ed.get());
        settle (p);
        editor->handlePresetMenuResult (3);   // 003 Bark Stage
        settle (p);
        editor->refreshPresetSelectionDisplay();
        check (editor->getPresetDisplayText() == "003: Bark Stage",
               "asterisk: none right after loading a preset");
        setParam (p, P::malletParameterID, 11.0f);
        editor->refreshPresetSelectionDisplay();
        check (editor->getPresetDisplayText() == "003: Bark Stage *",
               "asterisk: appears after a parameter edit");
        setParam (p, P::malletParameterID, 78.0f);   // back to preset value
        editor->refreshPresetSelectionDisplay();
        check (editor->getPresetDisplayText() == "003: Bark Stage",
               "asterisk: clears when the value returns to the preset");
        setParam (p, P::outputParameterID, -9.0f);   // Output is outside presets
        editor->refreshPresetSelectionDisplay();
        check (editor->getPresetDisplayText() == "003: Bark Stage",
               "asterisk: Output-only edit does not mark modified");
        setParam (p, P::malletParameterID, 11.0f);
        editor->handlePresetMenuResult (3);   // re-select: re-applies
        settle (p);
        editor->refreshPresetSelectionDisplay();
        check (editor->getPresetDisplayText() == "003: Bark Stage",
               "asterisk: clears on re-selecting the same preset");
        // A/B: B holds the clean preset, A gets edited.
        p.copyABSlotAToB();
        setParam (p, P::malletParameterID, 11.0f);
        editor->refreshPresetSelectionDisplay();
        check (editor->getPresetDisplayText() == "003: Bark Stage *",
               "asterisk: edited A slot is marked");
        p.setActiveABSlot (1);
        editor->refreshPresetSelectionDisplay();
        check (editor->getPresetDisplayText() == "003: Bark Stage",
               "asterisk: clean B slot is unmarked");
        p.setActiveABSlot (0);
        editor->refreshPresetSelectionDisplay();
        check (editor->getPresetDisplayText() == "003: Bark Stage *",
               "asterisk: switching back to edited A marks again");
        // Project reload: modified state keeps the asterisk,
        // clean state does not (fresh processor + editor).
        juce::MemoryBlock modifiedState; p.getStateInformation (modifiedState);
        {
            P p2; p2.prepareToPlay (SR, 512);
            p2.setStateInformation (modifiedState.getData(), (int) modifiedState.getSize());
            std::unique_ptr<juce::AudioProcessorEditor> ed2 (p2.createEditor());
            auto* editor2 = static_cast<ReviModalAudioProcessorEditor*> (ed2.get());
            check (editor2->getPresetDisplayText() == "003: Bark Stage *",
                   "asterisk: project reload with edits shows it");
        }
        p.setActiveABSlot (1);   // clean settings again
        juce::MemoryBlock cleanState; p.getStateInformation (cleanState);
        {
            P p2; p2.prepareToPlay (SR, 512);
            p2.setStateInformation (cleanState.getData(), (int) cleanState.getSize());
            std::unique_ptr<juce::AudioProcessorEditor> ed2 (p2.createEditor());
            auto* editor2 = static_cast<ReviModalAudioProcessorEditor*> (ed2.get());
            check (editor2->getPresetDisplayText() == "003: Bark Stage",
                   "asterisk: project reload without edits has none");
        }
    }
    {
        // User presets: load / edit / save-overwrite display.
        const juce::String name = "ReviModal Self Test";
        keisoplug::deleteUserPreset (name);
        P p; p.prepareToPlay (SR, 512);
        settle (p);
        setParam (p, P::malletParameterID, 44.0f);
        p.saveUserPreset (name);
        std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
        auto* editor = static_cast<ReviModalAudioProcessorEditor*> (ed.get());
        const int userId = 1000 + p.getUserPresetNames().indexOf (name);
        setParam (p, P::malletParameterID, 9.0f);
        editor->applyPresetMenuChoice (userId);
        check (editor->getPresetDisplayText() == "User: " + name,
               "asterisk: none right after loading a user preset");
        setParam (p, P::malletParameterID, 20.0f);
        editor->refreshPresetSelectionDisplay();
        check (editor->getPresetDisplayText() == "User: " + name + " *",
               "asterisk: user preset edit is marked");
        // Saving over the current user preset (the save flow
        // calls rebuildPresetMenu afterwards) clears it.
        p.saveUserPreset (name);
        editor->rebuildPresetMenu();
        check (editor->getPresetDisplayText() == "User: " + name,
               "asterisk: none right after saving a user preset");
        p.deleteUserPreset (name);
    }
    // --- PANIC stops everything ---
    {
        P p; p.prepareToPlay (SR, 512);
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::noteOn (1, 48, (juce::uint8) 120), 0);
        midi.addEvent (juce::MidiMessage::noteOn (1, 55, (juce::uint8) 120), 0);
        midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 120), 0);
        renderProc (p, 0.3, midi);
        p.panic();
        auto a = renderProc (p, 0.3);
        check (rmsRange (a.l, 0.1, 0.3) < 1.0e-3 && p.getActiveVoiceCount() == 0,
               "PANIC stops all voices");
    }
    std::printf ("%d checks, %d failures\n", checks, failures);
    std::printf (failures == 0 ? "ALL CHECKS PASSED\n" : "SOME CHECKS FAILED\n");
    return failures == 0 ? 0 : 1;
}
