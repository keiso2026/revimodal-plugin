#pragma once
#include <JuceHeader.h>
#include <array>
#include <cmath>
#include <complex>

// =====================================================================
// ReviModal DSP core: modal synthesis of struck resonators.
//
// Each voice is a bank of up to 16 damped complex resonators (the
// modes of a tine, reed, bar, tooth or tube). A note-on does not
// just switch the modes on: an excitation model turns mallet
// hardness, strike position and velocity into a per-mode excitation
// amount, so harder / faster strikes excite the higher modes more
// and striking at a mode's node suppresses that mode. Electric
// piano models add a per-voice pickup non-linearity (asymmetric
// tanh with first-order ADAA, zero latency) whose bark follows the
// decaying amplitude. Everything is generated - no samples, no
// sympathetic resonance, no modal reverb (see SPEC.md section 3).
//
// The processor owns MIDI handling and parameter smoothing for the
// output gain; this class owns voices and renders stereo audio.
// No file IO, no allocations in render().
// =====================================================================
namespace keisoplug
{

struct ModalParams
{
    int   model     = 0;      // 0..7, applied to newly struck notes
    float mallet    = 50.0f;  // 0..100 hardness
    float strike    = 30.0f;  // 0..100, 0 = centre, 100 = edge
    float noise     = 25.0f;  // 0..100 contact noise amount
    float decayPct  = 100.0f; // 25..200 % decay time scale
    float damping   = 50.0f;  // 0..100, higher = darker tail
    float body      = 50.0f;  // 0..100 body / resonator support
    float damper    = 60.0f;  // 0..100 note-off stopping speed
    float pickup    = 40.0f;  // 0..100 bark (electric piano models)
    float tremRate  = 4.5f;   // Hz
    float tremDepth = 0.0f;   // 0..100
    float width     = 50.0f;  // 0..100 pitch-based stereo spread
    float velSens   = 70.0f;  // 0..100
};

struct ModeDef
{
    float ratio;    // frequency ratio to the fundamental
    float gain;     // relative level at a medium strike
    float t60;      // decay time (s) at C4, Decay = 100 %
    float velSens;  // extra velocity exponent for this mode
    float shape;    // mode-shape order for the strike position
};

struct ModelDef
{
    const char* name;
    const ModeDef* modes;
    int numModes;
    float decayPitchExp;  // T60 halving rate per octave above C4
    float damperStrength; // 0 = note-off barely stops it, 1 = full
    float noiseCentreHz;  // contact noise band centre at C4
    float noiseTimeMs;    // contact noise decay time
    float noiseGain;
    float bodyRatio;      // body / resonator extra mode ratio
    float bodyT60;
    float bodyGain;       // at Body = 100
    float bodyEqHz;       // body peaking EQ centre
    bool  pickup;         // electric piano pickup non-linearity
    bool  stereoTremolo;  // true: L/R anti-phase, false: mono motor
    float gain;           // overall voice gain
    float contactMs;      // nominal mallet contact time (brightness)
    float lowTaperStart;  // MIDI note below which the fundamental tapers
    float lowTaperPerOctave; // fundamental gain factor per octave below it
    float lowHpHz;        // per-voice high-pass corner (small instruments
                          // cannot radiate deep bass, so theirs is high)
};

class PluginDSP
{
public:
    static constexpr int maxVoices = 32;
    static constexpr int maxModes  = 16;
    static constexpr int numModels = 8;

    static const ModelDef& getModelDef (int index);
    static const char* getModelName (int index) { return getModelDef (index).name; }

    void prepare (double newSampleRate, int /*maxBlockSize*/)
    {
        sampleRate = newSampleRate;
        reset();
    }

    void reset()
    {
        for (auto& v : voices) v = Voice {};
        tremPhase = 0.0;
        smoothedTremRate = 4.5f;
        smoothedTremDepth = 0.0f;
        smoothedWidth = 50.0f;
        smoothedPickup = 40.0f;
        smoothedBody = 50.0f;
        bendSemitones = bendTarget = 0.0f;
        modWheel = 0.0f;
        pedalDown = false;
        eqStateL = eqStateR = BiquadState {};
        hpStateL = hpStateR = HpState {};
        lastCoeffBend = -100.0f;   // force a coefficient refresh
        lastCoeffDecay = -1.0f;
        lastCoeffDamping = -1.0f;
        lastEqBody = -1.0f;
        lastEqModel = -1;
    }

    int getLatencySamples() const { return 0; }
    int getActiveVoiceCount() const
    {
        int n = 0;
        for (const auto& v : voices) if (v.active) ++n;
        return n;
    }

    void setPitchBendSemitones (float semis) { bendTarget = juce::jlimit (-2.0f, 2.0f, semis); }
    void setModWheel (float value01) { modWheel = juce::jlimit (0.0f, 1.0f, value01); }

    void setPedal (bool down, const ModalParams& params)
    {
        if (down == pedalDown) return;
        pedalDown = down;
        if (! down)
            for (auto& v : voices)
                if (v.active && v.pedalHeld && ! v.held)
                    startRelease (v, params.damper);
    }

    void noteOn (int midiNote, float velocity01, const ModalParams& params)
    {
        const auto& def = getModelDef (params.model);
        const float vel = juce::jlimit (0.01f, 1.0f, velocity01);
        const float sens = juce::jlimit (0.0f, 1.0f, params.velSens / 100.0f);

        // Re-striking the same note: fade the old voice out over
        // ~7 ms instead of cutting it (no click, no phase reset).
        for (auto& v : voices)
            if (v.active && v.note == midiNote && (v.held || v.pedalHeld))
            {
                v.held = false; v.pedalHeld = false;
                v.fadeRate = juce::jmax (v.fadeRate, 990.0f); // -60 dB in ~7 ms
            }

        Voice* voice = findFreeVoice();
        if (voice == nullptr)
            voice = stealQuietestVoice();
        initVoice (*voice, midiNote, vel, sens, def, params);
    }

    void noteOff (int midiNote, const ModalParams& params)
    {
        for (auto& v : voices)
            if (v.active && v.note == midiNote && v.held)
            {
                v.held = false;
                if (pedalDown) v.pedalHeld = true;
                else startRelease (v, params.damper);
            }
    }

    void allNotesOff (const ModalParams& params)
    {
        for (auto& v : voices)
            if (v.active && (v.held || v.pedalHeld))
            {
                v.held = false; v.pedalHeld = false;
                startRelease (v, params.damper);
            }
    }

    void panic()
    {
        for (auto& v : voices)
            if (v.active)
            {
                v.held = false; v.pedalHeld = false;
                v.fadeRate = juce::jmax (v.fadeRate, 2300.0f); // ~3 ms
            }
    }

    // Renders (writes, does not add) stereo audio for numSamples.
    void render (float* outL, float* outR, int numSamples, const ModalParams& params)
    {
        // Block-rate smoothing for parameters that affect sounding
        // voices (~5 ms time constant).
        const float alpha = 1.0f - std::exp (-(float) numSamples / (0.005f * (float) sampleRate));
        smoothedTremRate  += alpha * (params.tremRate  - smoothedTremRate);
        smoothedTremDepth += alpha * (params.tremDepth - smoothedTremDepth);
        smoothedWidth     += alpha * (params.width     - smoothedWidth);
        smoothedPickup    += alpha * (params.pickup    - smoothedPickup);
        smoothedBody      += alpha * (params.body      - smoothedBody);
        bendSemitones     += alpha * (bendTarget       - bendSemitones);
        if (std::abs (bendTarget - bendSemitones) < 0.0005f) bendSemitones = bendTarget;

        refreshCoefficientsIfNeeded (params);
        updateBodyEq (params);

        // Per-voice block-rate gains: pitch-based pan (Width) and
        // the release / steal fade coefficient.
        for (auto& v : voices)
        {
            if (! v.active) continue;
            const float pan = juce::jlimit (-1.0f, 1.0f, (float) (v.note - 60) / 36.0f)
                            * (smoothedWidth / 100.0f) * 0.7f;
            const float angle = (pan + 1.0f) * 0.25f * juce::MathConstants<float>::pi;
            v.panL = std::cos (angle);
            v.panR = std::sin (angle);
            v.fadeCoeff = std::exp (-v.fadeRate / (float) sampleRate);
        }

        const float depth01 = juce::jlimit (0.0f, 1.0f,
                                            smoothedTremDepth / 100.0f + modWheel * 0.8f);
        const double phaseInc = (double) smoothedTremRate / sampleRate;

        for (int n = 0; n < numSamples; ++n)
        {
            const float lfo = depth01 > 0.001f
                ? std::sin ((float) (tremPhase * juce::MathConstants<double>::twoPi)) : 0.0f;
            tremPhase += phaseInc;
            if (tremPhase >= 1.0) tremPhase -= 1.0;
            // Mono motor tremolo (vibraphone) vs anti-phase stereo
            // tremolo (electric piano).
            const float monoTrem  = 1.0f - depth01 * 0.38f * (0.5f - 0.5f * lfo);
            const float stereoL   = 1.0f - depth01 * 0.45f * (0.5f - 0.5f * lfo);
            const float stereoR   = 1.0f - depth01 * 0.45f * (0.5f + 0.5f * lfo);

            float sumL = 0.0f, sumR = 0.0f;
            for (auto& v : voices)
            {
                if (! v.active) continue;
                const float s = renderVoiceSample (v);
                const float tL = v.stereoTremolo ? stereoL : monoTrem;
                const float tR = v.stereoTremolo ? stereoR : monoTrem;
                sumL += s * v.panL * tL;
                sumR += s * v.panR * tR;
            }
            outL[n] = processHighPass (hpStateL, processEq (eqStateL, sumL));
            outR[n] = processHighPass (hpStateR, processEq (eqStateR, sumR));
        }

        // Retire voices that have decayed below audibility.
        for (auto& v : voices)
        {
            if (! v.active) continue;
            float level = 0.0f;
            for (int i = 0; i < v.numModes; ++i)
                level += std::abs (v.modes[(size_t) i].z);
            v.level = level * v.fadeGain;
            if (v.level < 2.0e-5f && v.noiseEnv < 1.0e-4f)
                v.active = false;
        }
    }

private:
    struct ModeState
    {
        std::complex<float> z { 0.0f, 0.0f };
        std::complex<float> coeff { 0.0f, 0.0f };
        float freq = 440.0f;    // base frequency (before bend)
        float ratio = 1.0f;
        float t60Base = 1.0f;   // at this pitch, before Decay/Damping
    };

    struct Voice
    {
        bool active = false;
        bool held = false;
        bool pedalHeld = false;
        int note = -1;
        int model = 0;
        bool pickupEnabled = false;
        bool stereoTremolo = false;
        std::array<ModeState, maxModes> modes {};
        int numModes = 0;
        float level = 0.0f;
        float fadeGain = 1.0f;
        float fadeRate = 0.0f;   // extra decay, 1/s
        float fadeCoeff = 1.0f;
        float panL = 0.7071f, panR = 0.7071f;
        // Contact noise
        uint32_t rng = 0x1234567u;
        float noiseSvfLow = 0.0f, noiseSvfBand = 0.0f;
        float noiseSvfCoeff = 0.0f;
        float noiseEnv = 0.0f, noiseEnvCoeff = 0.0f, noiseAmp = 0.0f;
        // Pickup ADAA state
        float pickupPrevX = 0.0f;
        bool pickupPrimed = false;
        // Per-voice model high-pass (RBJ biquad, Q = 1/sqrt(2))
        float hpB0 = 1.0f, hpB1 = 0.0f, hpB2 = 0.0f, hpA1 = 0.0f, hpA2 = 0.0f;
        float hpX1 = 0.0f, hpX2 = 0.0f, hpY1 = 0.0f, hpY2 = 0.0f;
    };

    struct BiquadState { float x1 = 0, x2 = 0, y1 = 0, y2 = 0; };
    struct HpState { float x1 = 0, y1 = 0; };

    Voice* findFreeVoice()
    {
        for (auto& v : voices) if (! v.active) return &v;
        return nullptr;
    }

    Voice* stealQuietestVoice()
    {
        Voice* quietest = &voices[0];
        for (auto& v : voices)
            if (v.level < quietest->level) quietest = &v;
        return quietest;
    }

    void startRelease (Voice& v, float damperKnob)
    {
        const auto& def = getModelDef (v.model);
        const float d = juce::jlimit (0.0f, 1.0f, damperKnob / 100.0f);
        const float rate = def.damperStrength * (2.0f + 60.0f * d * d);
        v.fadeRate = juce::jmax (v.fadeRate, rate);
        v.pedalHeld = false;
    }

    float nextRandom01 (uint32_t& state)
    {
        // xorshift32; deterministic per voice seed.
        state ^= state << 13; state ^= state >> 17; state ^= state << 5;
        return (float) (state >> 8) * (1.0f / 16777216.0f);
    }

    void initVoice (Voice& v, int midiNote, float vel, float sens,
                    const ModelDef& def, const ModalParams& params)
    {
        v = Voice {};
        v.active = true;
        v.held = true;
        v.note = midiNote;
        v.model = params.model;
        v.pickupEnabled = def.pickup;
        v.stereoTremolo = def.stereoTremolo;
        {
            const float w0 = 2.0f * juce::MathConstants<float>::pi
                           * def.lowHpHz / (float) sampleRate;
            const float alpha = std::sin (w0) * 0.70710678f; // Q = 1/sqrt(2)
            const float cosw = std::cos (w0);
            const float a0 = 1.0f + alpha;
            v.hpB0 = (1.0f + cosw) * 0.5f / a0;
            v.hpB1 = -(1.0f + cosw) / a0;
            v.hpB2 = v.hpB0;
            v.hpA1 = -2.0f * cosw / a0;
            v.hpA2 = (1.0f - alpha) / a0;
        }
        v.rng = 0x9e3779b9u ^ (uint32_t) (++noteCounter * 2654435761u)
              ^ (uint32_t) (midiNote * 40503);
        if (v.rng == 0) v.rng = 0x1234567u;

        const double f0 = 440.0 * std::pow (2.0, (midiNote - 69) / 12.0);
        const float velAmp = (1.0f - sens) * 0.72f + sens * std::pow (vel, 1.45f);
        const float hardness = juce::jlimit (0.0f, 1.0f,
            params.mallet / 100.0f + (vel - 0.55f) * 0.55f * sens);
        // Low-register correction (v1.0.2): below C4 the tone
        // used to turn clangy and fake - every mode passed the
        // excitation corner, high modes rang as long as the
        // fundamental, and the fundamental itself felt thin.
        // lowAmount ramps 0 at C4 to 1 at C2 and below; at C4
        // and above nothing changes.
        const float octavesBelowC4 = juce::jmax (0.0f, (60.0f - (float) midiNote) / 12.0f);
        const float lowAmount = juce::jlimit (0.0f, 1.0f, octavesBelowC4 * 0.5f);
        // Excitation spectrum corner: harder / faster strikes keep
        // the higher modes. The corner follows the pitch down
        // below C4 (about -1.2 octaves per octave), so low notes
        // excite their high modes relatively less instead of
        // passing them all under a fixed absolute corner.
        const float exciteFc = 900.0f * std::exp (2.6f * hardness) * (1.8f / def.contactMs)
                             * juce::jmax (0.15f, std::pow (2.0f, -1.2f * octavesBelowC4));
        // Strike position along the bar: 0.5 = centre, 0.08 = edge.
        const float strikeX = 0.5f - 0.42f * juce::jlimit (0.0f, 1.0f, params.strike / 100.0f);
        const float pitchDecay = std::pow (2.0f, -(float) (midiNote - 60) / 12.0f * def.decayPitchExp);
        // Fundamental level: the balance against the harmonics
        // is fixed by the excitation corner and decay sharing
        // above, NOT by boosting the fundamental - an earlier
        // +35 % lift plus the beating partner and the body mode
        // stacked at the same frequency and the low end came
        // out excessive and unreal. Instead the fundamental
        // tapers below a per-model start note, by a per-model
        // factor per octave (ModelDef lowTaper*): small
        // instruments (music box, kalimba, glockenspiel) thin
        // out strongly below their real range, electric pianos
        // only gently, marimba hardly at all (its low range is
        // real). The body mode, which sits on the fundamental
        // in most models, tapers faster still below C3 (extra
        // x0.40 per octave), so very low notes stop swelling.
        // Second pass after a listening check (and a second
        // opinion from Gemini, which heard the same excess):
        // tapers strengthened across the board, small
        // instruments most, plus a per-voice model high-pass
        // (lowHpHz) and a shorter low fundamental sustain on
        // the electric pianos - the 50-100 Hz tail was still
        // dragging and small instruments still sounded like
        // synth bass below their real range.
        const float octavesBelowC3 = juce::jmax (0.0f, (48.0f - (float) midiNote) / 12.0f);
        const float octavesBelowTaper = juce::jmax (0.0f,
            (def.lowTaperStart - (float) midiNote) / 12.0f);
        const float fundamentalTaper = juce::jmax (0.05f,
            std::pow (def.lowTaperPerOctave, octavesBelowTaper));
        const float bodyTaper = std::pow (0.40f, octavesBelowC3);

        float tableNormSq = 0.0f;
        for (int i = 0; i < def.numModes; ++i)
            tableNormSq += def.modes[i].gain * def.modes[i].gain;
        const float norm = def.gain * velAmp / std::sqrt (juce::jmax (0.05f, tableNormSq));

        int count = 0;
        auto addMode = [&] (float ratio, float gain, float t60, float shape, float velExp,
                            bool fundamentalLike = false, float taperAmount = 1.0f)
        {
            if (count >= maxModes || gain <= 0.0f) return;
            const double freq = f0 * (double) ratio;
            const double nyqFrac = freq / sampleRate;
            if (nyqFrac > 0.45) return;
            const float nyqFade = nyqFrac > 0.35
                ? (float) ((0.45 - nyqFrac) / 0.10) : 1.0f;
            const float spectrum = 1.0f / (1.0f + std::pow ((float) freq / exciteFc, 2.0f));
            const float shapeFactor = 0.12f + 0.88f * std::abs (
                std::sin (juce::MathConstants<float>::pi * shape * strikeX));
            const float velFactor = std::pow (vel, velExp * sens);
            // Small per-strike variation so repeats are not identical.
            const float cents = (nextRandom01 (v.rng) * 2.0f - 1.0f)
                              * (ratio < 1.5f ? 1.5f : 3.0f);
            const float gainJitter = std::pow (2.0f, (nextRandom01 (v.rng) * 2.0f - 1.0f) * 0.7f / 6.0f);
            auto& m = v.modes[(size_t) count++];
            m.ratio = ratio;
            m.freq = (float) (freq * std::pow (2.0, cents / 1200.0));
            // Below C4 the pitch-decay lengthening is shared out
            // by mode order: the fundamental keeps the full
            // lengthening, high modes get progressively less, so
            // they still die away quickly on low notes instead of
            // ringing on. At C4 and above pitchDecay applies
            // uniformly, exactly as before.
            // Fundamental-like modes also get only part of the
            // lengthening below C4 (electric pianos least), so
            // the low sustain settles sooner instead of a deep
            // fundamental dragging on under the harmonics.
            const float decayShare = midiNote < 60
                ? (fundamentalLike
                       ? (def.pickup ? 0.55f : 0.80f)
                       : 1.0f / (1.0f + juce::jmax (0.0f, std::log2 (ratio))))
                : 1.0f;
            m.t60Base = juce::jlimit (0.02f, 20.0f,
                                      t60 * std::pow (pitchDecay, decayShare));
            const float amp = gain * spectrum * shapeFactor * velFactor
                            * nyqFade * gainJitter * norm
                            * (fundamentalLike
                                   ? std::pow (fundamentalTaper, taperAmount)
                                   : 1.0f);
            // Sine phase: starts at zero, rises over a quarter period.
            m.z = { 0.0f, -amp };
        };

        for (int i = 0; i < def.numModes; ++i)
        {
            const auto& md = def.modes[i];
            // The tubular bell hum (ratio 0.5) is a real
            // component of the instrument, so it takes only a
            // third of the taper; the output high-pass still
            // keeps the subsonic wobble out.
            addMode (md.ratio, md.gain, md.t60, md.shape, md.velSens,
                     md.ratio <= 1.01f, md.ratio < 0.75f ? 0.3f : 1.0f);
        }
        // Beating partner for the fundamental on low notes: a
        // second fundamental a few cents sharp, faded in below
        // C4 (20 % of the fundamental at C2), so long low tones
        // slowly breathe instead of sitting perfectly still.
        // One extra mode per voice, well inside the 16 cap.
        if (lowAmount > 0.01f)
            for (int i = 0; i < def.numModes; ++i)
                if (std::abs (def.modes[i].ratio - 1.0f) < 0.01f)
                {
                    const auto& md = def.modes[i];
                    addMode (md.ratio * std::pow (2.0f, 9.0f / 1200.0f),
                             md.gain * 0.20f * lowAmount, md.t60,
                             md.shape, md.velSens, true);
                    break;
                }
        // Body / resonator support mode (tube, tone bar, box).
        const float bodyGain = def.bodyGain * juce::jlimit (0.0f, 1.0f, params.body / 100.0f)
                             * bodyTaper;
        if (bodyGain > 0.001f)
            addMode (def.bodyRatio, bodyGain, def.bodyT60, 1.0f, 0.0f, true);
        v.numModes = count;
        v.level = 1.0f;
        updateVoiceCoefficients (v, params);

        // Contact noise burst.
        const float centre = juce::jlimit (300.0f, 9000.0f,
            def.noiseCentreHz * std::pow (2.0f, (float) (midiNote - 60) / 24.0f));
        v.noiseSvfCoeff = 2.0f * std::sin (juce::MathConstants<float>::pi * centre / (float) sampleRate);
        const float noiseTau = def.noiseTimeMs * 0.001f * (0.7f + 0.6f * hardness);
        v.noiseEnvCoeff = std::exp (-1.0f / (noiseTau * (float) sampleRate));
        v.noiseEnv = 1.0f;
        v.noiseAmp = def.noiseGain * juce::jlimit (0.0f, 1.0f, params.noise / 100.0f)
                   * velAmp * 4.0f;
    }

    void updateVoiceCoefficients (Voice& v, const ModalParams& params)
    {
        const float bendRatio = std::pow (2.0f, bendSemitones / 12.0f);
        const float decayScale = juce::jlimit (0.25f, 2.0f, params.decayPct / 100.0f);
        const float dampAmount = (juce::jlimit (0.0f, 100.0f, params.damping) - 50.0f) / 50.0f;
        for (int i = 0; i < v.numModes; ++i)
        {
            auto& m = v.modes[(size_t) i];
            const float dampFactor = std::pow (juce::jmax (0.05f, m.ratio), -dampAmount * 0.5f);
            const float t60 = juce::jlimit (0.01f, 30.0f, m.t60Base * decayScale * dampFactor);
            const float mag = std::exp (-6.907755f / (t60 * (float) sampleRate));
            const float theta = 2.0f * juce::MathConstants<float>::pi
                              * m.freq * bendRatio / (float) sampleRate;
            m.coeff = std::polar (mag, theta);
        }
    }

    void refreshCoefficientsIfNeeded (const ModalParams& params)
    {
        if (std::abs (bendSemitones - lastCoeffBend) < 0.0005f
            && std::abs (params.decayPct - lastCoeffDecay) < 0.01f
            && std::abs (params.damping - lastCoeffDamping) < 0.01f)
            return;
        lastCoeffBend = bendSemitones;
        lastCoeffDecay = params.decayPct;
        lastCoeffDamping = params.damping;
        for (auto& v : voices)
            if (v.active) updateVoiceCoefficients (v, params);
    }

    void updateBodyEq (const ModalParams& params)
    {
        if (std::abs (smoothedBody - lastEqBody) < 0.05f && params.model == lastEqModel)
            return;
        lastEqBody = smoothedBody;
        lastEqModel = params.model;
        const auto& def = getModelDef (params.model);
        const float gainDb = (smoothedBody / 100.0f) * 5.0f;
        const float A = std::pow (10.0f, gainDb / 40.0f);
        const float w0 = 2.0f * juce::MathConstants<float>::pi * def.bodyEqHz / (float) sampleRate;
        const float alpha = std::sin (w0) / (2.0f * 0.9f);
        const float cosw = std::cos (w0);
        const float a0 = 1.0f + alpha / A;
        eqB0 = (1.0f + alpha * A) / a0;
        eqB1 = (-2.0f * cosw) / a0;
        eqB2 = (1.0f - alpha * A) / a0;
        eqA1 = (-2.0f * cosw) / a0;
        eqA2 = (1.0f - alpha / A) / a0;
    }

    float processEq (BiquadState& s, float x)
    {
        const float y = eqB0 * x + eqB1 * s.x1 + eqB2 * s.x2
                      - eqA1 * s.y1 - eqA2 * s.y2;
        s.x2 = s.x1; s.x1 = x; s.y2 = s.y1; s.y1 = y;
        return y;
    }

    // Gentle output high-pass (one-pole DC blocker, ~25 Hz):
    // removes the subsonic envelope wobble from the asymmetric
    // pickup saturation and any DC, without touching the
    // audible fundamental (about -0.6 dB at C2, -1.4 dB at E1).
    float processHighPass (HpState& s, float x)
    {
        const float r = std::exp (-2.0f * juce::MathConstants<float>::pi
                                  * 25.0f / (float) sampleRate);
        const float y = x - s.x1 + r * s.y1;
        s.x1 = x; s.y1 = y;
        return y;
    }

    // Asymmetric soft saturation with first-order ADAA.
    float pickupShape (float x, float drive, float bias, float normSat)
    {
        return (std::tanh (drive * (x + bias)) - std::tanh (drive * bias)) / normSat;
    }
    float pickupShapeIntegral (float x, float drive, float bias, float normSat)
    {
        const float t = drive * (x + bias);
        const float at = std::abs (t);
        const float logCosh = at + std::log1p (std::exp (-2.0f * at))
                            - 0.6931472f;
        return (logCosh / drive - std::tanh (drive * bias) * x) / normSat;
    }
    float processPickup (Voice& v, float x)
    {
        const float amount = juce::jlimit (0.0f, 1.0f, smoothedPickup / 100.0f);
        if (amount <= 0.001f) { v.pickupPrevX = x; v.pickupPrimed = true; return x; }
        const float drive = 1.2f + 5.5f * std::pow (amount, 1.4f);
        const float bias = 0.15f;
        const float normSat = std::tanh (drive * (0.65f + bias)) - std::tanh (drive * bias);
        float wet;
        if (! v.pickupPrimed || std::abs (x - v.pickupPrevX) < 1.0e-5f)
            wet = pickupShape (x, drive, bias, normSat);
        else
            wet = (pickupShapeIntegral (x, drive, bias, normSat)
                 - pickupShapeIntegral (v.pickupPrevX, drive, bias, normSat))
                / (x - v.pickupPrevX);
        v.pickupPrevX = x;
        v.pickupPrimed = true;
        const float blend = juce::jmin (1.0f, amount * 1.25f);
        return (1.0f - blend) * x + blend * wet;
    }

    float renderVoiceSample (Voice& v)
    {
        float s = 0.0f;
        for (int i = 0; i < v.numModes; ++i)
        {
            auto& m = v.modes[(size_t) i];
            const float zr = m.z.real(), zi = m.z.imag();
            m.z = { zr * m.coeff.real() - zi * m.coeff.imag(),
                    zr * m.coeff.imag() + zi * m.coeff.real() };
            s += m.z.real();
        }
        if (v.noiseEnv > 1.0e-4f)
        {
            if (v.noiseAmp > 0.0f)
            {
                const float white = nextRandom01 (v.rng) * 2.0f - 1.0f;
                v.noiseSvfLow += v.noiseSvfCoeff * v.noiseSvfBand;
                const float high = white - v.noiseSvfLow - v.noiseSvfBand;
                v.noiseSvfBand += v.noiseSvfCoeff * high;
                s += v.noiseSvfBand * v.noiseEnv * v.noiseAmp;
            }
            v.noiseEnv *= v.noiseEnvCoeff;
        }
        if (v.pickupEnabled)
            s = processPickup (v, s);
        {
            const float y = v.hpB0 * s + v.hpB1 * v.hpX1 + v.hpB2 * v.hpX2
                          - v.hpA1 * v.hpY1 - v.hpA2 * v.hpY2;
            v.hpX2 = v.hpX1; v.hpX1 = s; v.hpY2 = v.hpY1; v.hpY1 = y;
            s = y;
        }
        v.fadeGain *= v.fadeCoeff;
        return s * v.fadeGain;
    }

    double sampleRate = 44100.0;
    std::array<Voice, maxVoices> voices {};
    uint32_t noteCounter = 0;
    bool pedalDown = false;
    float bendSemitones = 0.0f, bendTarget = 0.0f;
    float modWheel = 0.0f;
    double tremPhase = 0.0;
    float smoothedTremRate = 4.5f, smoothedTremDepth = 0.0f;
    float smoothedWidth = 50.0f, smoothedPickup = 40.0f, smoothedBody = 50.0f;
    float lastCoeffBend = -100.0f, lastCoeffDecay = -1.0f, lastCoeffDamping = -1.0f;
    float lastEqBody = -1.0f;
    int lastEqModel = -1;
    float eqB0 = 1.0f, eqB1 = 0.0f, eqB2 = 0.0f, eqA1 = 0.0f, eqA2 = 0.0f;
    BiquadState eqStateL, eqStateR;
    HpState hpStateL, hpStateR;
};

// ---------------------------------------------------------------------
// Mode tables. Ratios are the inharmonic partial series of each
// resonator family (tuned bars near 1/4/10, free bars at the
// squared beam ratios 1/2.76/5.40/8.93..., cantilever teeth near
// 1/6.27/17.5, bell hum/prime/tierce...). T60 values are at C4.
// ---------------------------------------------------------------------
namespace modalmodels
{
inline const ModeDef tineModes[] = {
    { 1.00f, 1.00f, 7.0f, 0.0f, 1.0f },
    { 2.00f, 0.25f, 2.5f, 0.3f, 2.0f },
    { 3.01f, 0.12f, 1.2f, 0.5f, 3.0f },
    { 4.16f, 0.35f, 0.35f, 0.8f, 4.0f },
    { 6.27f, 0.28f, 0.22f, 0.9f, 5.0f },
    { 9.40f, 0.15f, 0.12f, 1.0f, 6.0f },
    { 13.90f, 0.08f, 0.07f, 1.0f, 7.0f },
    { 19.70f, 0.04f, 0.04f, 1.0f, 8.0f },
};
inline const ModeDef reedModes[] = {
    { 1.00f, 1.00f, 4.5f, 0.0f, 1.0f },
    { 2.00f, 0.45f, 1.8f, 0.3f, 2.0f },
    { 3.00f, 0.30f, 0.9f, 0.5f, 3.0f },
    { 4.02f, 0.22f, 0.5f, 0.7f, 4.0f },
    { 5.43f, 0.18f, 0.28f, 0.9f, 5.0f },
    { 7.90f, 0.12f, 0.15f, 1.0f, 6.0f },
    { 11.20f, 0.07f, 0.08f, 1.0f, 7.0f },
    { 15.60f, 0.04f, 0.05f, 1.0f, 8.0f },
};
inline const ModeDef marimbaModes[] = {
    { 1.00f, 1.00f, 1.6f, 0.0f, 1.0f },
    { 3.92f, 0.35f, 0.5f, 0.5f, 2.0f },
    { 9.24f, 0.18f, 0.22f, 0.8f, 3.0f },
    { 16.80f, 0.07f, 0.10f, 1.0f, 4.0f },
    { 25.00f, 0.03f, 0.05f, 1.0f, 5.0f },
};
inline const ModeDef vibraphoneModes[] = {
    { 1.00f, 1.00f, 8.0f, 0.0f, 1.0f },
    { 3.98f, 0.30f, 2.0f, 0.5f, 2.0f },
    { 9.96f, 0.15f, 0.8f, 0.8f, 3.0f },
    { 18.00f, 0.05f, 0.3f, 1.0f, 4.0f },
};
inline const ModeDef kalimbaModes[] = {
    { 1.00f, 1.00f, 2.2f, 0.0f, 1.0f },
    { 2.02f, 0.18f, 0.7f, 0.4f, 2.0f },
    { 6.27f, 0.22f, 0.35f, 0.8f, 3.0f },
    { 10.80f, 0.08f, 0.15f, 1.0f, 4.0f },
    { 17.50f, 0.05f, 0.08f, 1.0f, 5.0f },
};
inline const ModeDef musicBoxModes[] = {
    { 1.00f, 1.00f, 3.5f, 0.0f, 1.0f },
    { 2.76f, 0.40f, 1.6f, 0.4f, 2.0f },
    { 5.40f, 0.25f, 0.9f, 0.7f, 3.0f },
    { 8.93f, 0.15f, 0.5f, 0.9f, 4.0f },
    { 13.30f, 0.08f, 0.25f, 1.0f, 5.0f },
    { 18.60f, 0.05f, 0.12f, 1.0f, 6.0f },
};
inline const ModeDef glockenspielModes[] = {
    { 1.00f, 1.00f, 2.5f, 0.0f, 1.0f },
    { 2.76f, 0.55f, 1.4f, 0.4f, 2.0f },
    { 5.40f, 0.40f, 0.8f, 0.7f, 3.0f },
    { 8.93f, 0.28f, 0.45f, 0.9f, 4.0f },
    { 13.30f, 0.18f, 0.25f, 1.0f, 5.0f },
    { 18.60f, 0.10f, 0.12f, 1.0f, 6.0f },
    { 24.80f, 0.05f, 0.06f, 1.0f, 7.0f },
};
inline const ModeDef tubularBellModes[] = {
    { 0.50f, 0.35f, 6.0f, 0.0f, 1.0f },
    { 1.00f, 1.00f, 5.0f, 0.0f, 1.0f },
    { 1.19f, 0.30f, 3.0f, 0.3f, 2.0f },
    { 1.50f, 0.25f, 2.5f, 0.4f, 2.0f },
    { 2.00f, 0.45f, 3.5f, 0.4f, 3.0f },
    { 2.74f, 0.30f, 1.8f, 0.7f, 4.0f },
    { 3.36f, 0.22f, 1.2f, 0.8f, 5.0f },
    { 4.07f, 0.18f, 0.8f, 0.9f, 6.0f },
    { 5.43f, 0.10f, 0.4f, 1.0f, 7.0f },
    { 6.79f, 0.06f, 0.2f, 1.0f, 8.0f },
};

// name, modes, count, decayPitchExp, damperStrength, noiseCentre,
// noiseTimeMs, noiseGain, bodyRatio, bodyT60, bodyGain, bodyEqHz,
// pickup, stereoTremolo, gain, contactMs, lowTaperStart,
// lowTaperPerOctave, lowHpHz. Taper/HP settings follow each
// instrument's real size/range (strengthened in the v1.0.2
// second pass): electric pianos from D3 with a 35 Hz voice
// high-pass, marimba only below D2 / 30 Hz, vibraphone from
// D3 / 45 Hz, kalimba strong from A3 / 90 Hz, music box and
// glockenspiel strongest from D4 / 120 and 110 Hz, tubular
// bell weak from A2 / 30 Hz (hum mostly exempt, see initVoice).
inline const ModelDef modelDefs[PluginDSP::numModels] = {
    { "Tine Piano",   tineModes,         8, 0.35f, 0.90f, 1800.0f, 12.0f, 0.50f, 1.0f, 9.0f, 0.35f, 180.0f,  true,  true,  0.50f, 1.6f, 50.0f, 0.68f, 35.0f },
    { "Reed Piano",   reedModes,         8, 0.35f, 0.90f, 2400.0f, 10.0f, 0.55f, 1.0f, 5.0f, 0.25f, 300.0f,  true,  true,  0.46f, 1.5f, 50.0f, 0.68f, 35.0f },
    { "Marimba",      marimbaModes,      5, 0.50f, 0.35f, 900.0f,  18.0f, 0.45f, 1.0f, 2.2f, 0.45f, 240.0f,  false, false, 0.56f, 3.0f, 38.0f, 0.70f, 30.0f },
    { "Vibraphone",   vibraphoneModes,   4, 0.40f, 1.00f, 1200.0f, 14.0f, 0.40f, 1.0f, 9.0f, 0.40f, 200.0f,  false, false, 0.50f, 2.2f, 50.0f, 0.58f, 45.0f },
    { "Kalimba",      kalimbaModes,      5, 0.45f, 0.70f, 2600.0f, 8.0f,  0.60f, 1.0f, 2.8f, 0.20f, 500.0f,  false, false, 0.53f, 1.4f, 57.0f, 0.38f, 90.0f },
    { "Music Box",    musicBoxModes,     6, 0.40f, 0.04f, 4200.0f, 6.0f,  0.50f, 2.0f, 2.0f, 0.15f, 1200.0f, false, false, 0.44f, 1.0f, 62.0f, 0.34f, 120.0f },
    { "Glockenspiel", glockenspielModes, 7, 0.45f, 0.10f, 3600.0f, 8.0f,  0.55f, 1.0f, 3.0f, 0.15f, 2000.0f, false, false, 0.40f, 1.2f, 62.0f, 0.38f, 110.0f },
    { "Tubular Bell", tubularBellModes, 10, 0.30f, 0.80f, 1500.0f, 16.0f, 0.45f, 0.5f, 7.0f, 0.20f, 300.0f,  false, false, 0.44f, 2.0f, 45.0f, 0.80f, 30.0f },
};
} // namespace modalmodels

inline const ModelDef& PluginDSP::getModelDef (int index)
{
    return modalmodels::modelDefs[juce::jlimit (0, numModels - 1, index)];
}

} // namespace keisoplug
