#pragma once
#include <JuceHeader.h>
#include "ParameterSnapshot.h"
#include "PluginDSP.h"

// ReviModal processor. Based on the shared keiso template (APVTS,
// user presets, A/B comparison slots persisted in the DAW state,
// factory preset hook with the preset re-selection fix), converted
// to an instrument: no ON checkbox / bypass, no Mix, MIDI input
// with sample-accurate note / pedal / bend handling and voice
// management in the DSP core (PluginDSP.h). Output is excluded
// from factory presets, user presets and A/B snapshots (SPEC.md).
class ReviModalAudioProcessor final : public juce::AudioProcessor
{
public:
    ReviModalAudioProcessor(); ~ReviModalAudioProcessor() override;
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 15.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;
    juce::AudioProcessorValueTreeState& getValueTreeState() { return apvts; }
    keisoplug::ParameterSnapshot captureParameterSnapshot();
    void applyParameterSnapshot (const keisoplug::ParameterSnapshot& snapshot);
    int getActiveABSlot() const { return activeABSlot; }
    void setActiveABSlot (int slot);
    void copyABSlotAToB();
    const keisoplug::ParameterSnapshot& getABSlot (int slot) const { return slot == 1 ? abSlotB : abSlotA; }
    juce::StringArray getUserPresetNames() const { return keisoplug::listUserPresetNames(); }
    bool userPresetExists (const juce::String& name) const { return keisoplug::userPresetExists (name); }
    bool saveUserPreset (const juce::String& name);
    bool loadUserPreset (const juce::String& name);
    // GUI preset-menu re-selection: choosing the factory preset
    // that is ALREADY current changes no parameter value, so the
    // processBlock change poll (applyPresetIfChanged) would never
    // re-apply it. The editor calls this right after setting the
    // preset parameter from the menu; the next processBlock then
    // applies that preset once more. (Pattern proven in ReviDrum V
    // v1.2.1/v1.2.2 - the editor half is a plain button trigger +
    // the editor's own PopupMenu; keep the two halves together.)
    void requestPresetReapply (int index) { pendingPresetReapply.store (index); }
    bool deleteUserPreset (const juce::String& name);
    // Preset-modified indicator (v1.0.2): the editor appends
    // " *" to the preset name while the current settings differ
    // from the loaded preset. getFactoryPresetReference() /
    // getUserPresetReference() return the values that preset
    // sets (Output and the preset selector are never part of a
    // reference), and currentSettingsMatchReference() compares
    // the live parameters against such a reference in
    // normalised (0..1) space with a small tolerance, so float
    // round-trips never produce a false "*". Message-thread /
    // editor use only - never call from the audio thread.
    keisoplug::ParameterSnapshot getFactoryPresetReference (int index) const;
    bool getUserPresetReference (const juce::String& name,
                                 keisoplug::ParameterSnapshot& outReference) const;
    bool currentSettingsMatchReference (const keisoplug::ParameterSnapshot& reference) const;
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    // PANIC button: stop every voice (fast fade, no click). Called
    // from the message thread; consumed in processBlock.
    void panic() { panicRequested.store (true); }
    int getActiveVoiceCount() const { return dsp.getActiveVoiceCount(); }
    int getPeakVoiceCount() const { return dsp.getPeakVoiceCount(); }
    int getVoiceStealCount() const { return dsp.getVoiceStealCount(); }
    void resetVoiceDiagnostics() { dsp.resetVoiceDiagnostics(); }
    static constexpr int maxVoices = keisoplug::PluginDSP::maxVoices;
    // Parameter IDs (identifiers: never change after shipping).
    static constexpr const char* outputParameterID  = "output";
    static constexpr const char* presetParameterID  = "preset";
    static constexpr const char* modelParameterID   = "model";
    static constexpr const char* malletParameterID  = "mallet";
    static constexpr const char* strikeParameterID  = "strike";
    static constexpr const char* noiseParameterID   = "noise";
    static constexpr const char* decayParameterID   = "decay";
    static constexpr const char* dampingParameterID = "damping";
    static constexpr const char* bodyParameterID    = "body";
    static constexpr const char* damperParameterID  = "damper";
    static constexpr const char* pickupParameterID  = "pickup";
    static constexpr const char* tremRateParameterID  = "tremRate";
    static constexpr const char* tremDepthParameterID = "tremDepth";
    static constexpr const char* widthParameterID   = "width";
    static constexpr const char* velSensParameterID = "velSens";
    // PROTOTYPE parameters (v1.0.4, temporary trial controls -
    // may be removed once the attack balance settles). IDs are
    // proto-prefixed so they are easy to find and strip out.
    // Excluded from factory/user presets, A/B snapshots and
    // the preset-modified asterisk, like Output.
    static constexpr const char* protoContactLevelParameterID  = "protoContactLevel";
    static constexpr const char* protoContactAttackParameterID = "protoContactAttack";
    static constexpr const char* protoToneLevelParameterID     = "protoToneLevel";
    static constexpr const char* protoToneAttackParameterID    = "protoToneAttack";
    static bool isPrototypeParameterID (const juce::String& id)
    {
        return id == protoContactLevelParameterID
            || id == protoContactAttackParameterID
            || id == protoToneLevelParameterID
            || id == protoToneAttackParameterID;
    }
    static constexpr int numFactoryPresets = 40;
private:
    void applyPresetIfChanged();
    void applyFactoryPreset (int index);
    void setParameterValue (const char* parameterID, float plainValue);
    keisoplug::ModalParams readModalParams() const;
    void handleMidiMessage (const juce::MidiMessage& message,
                            const keisoplug::ModalParams& params);
    void refreshUserPresetCache();
    juce::AudioProcessorValueTreeState apvts;
    std::atomic<float>* outputParameter = nullptr;
    std::atomic<float>* presetParameter = nullptr;
    std::atomic<float>* modelParameter = nullptr;
    std::atomic<float>* malletParameter = nullptr;
    std::atomic<float>* strikeParameter = nullptr;
    std::atomic<float>* noiseParameter = nullptr;
    std::atomic<float>* decayParameter = nullptr;
    std::atomic<float>* dampingParameter = nullptr;
    std::atomic<float>* bodyParameter = nullptr;
    std::atomic<float>* damperParameter = nullptr;
    std::atomic<float>* pickupParameter = nullptr;
    std::atomic<float>* tremRateParameter = nullptr;
    std::atomic<float>* tremDepthParameter = nullptr;
    std::atomic<float>* widthParameter = nullptr;
    std::atomic<float>* velSensParameter = nullptr;
    std::atomic<float>* protoContactLevelParameter = nullptr;
    std::atomic<float>* protoContactAttackParameter = nullptr;
    std::atomic<float>* protoToneLevelParameter = nullptr;
    std::atomic<float>* protoToneAttackParameter = nullptr;
    int lastPreset = -1;
    // Editor-requested re-application of the current factory
    // preset; consumed by applyPresetIfChanged(). -1 = none.
    std::atomic<int> pendingPresetReapply { -1 };
    std::atomic<bool> panicRequested { false };
    keisoplug::ParameterSnapshot abSlotA, abSlotB; int activeABSlot = 0;
    // User preset snapshots cached on the message thread so that
    // program changes (PC40+) never do file IO on the audio thread.
    std::vector<std::pair<juce::String, keisoplug::ParameterSnapshot>> userPresetCache;
    double currentSampleRate = 44100.0;
    keisoplug::PluginDSP dsp;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutput;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ReviModalAudioProcessor)
};
