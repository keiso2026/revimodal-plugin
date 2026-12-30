#pragma once
#include <JuceHeader.h>
#include "PluginProcessor.h"
#include <array>

// ReviModal editor. Template common parts: title (plugin name
// ONLY - no vendor name, standing rule), preset menu with factory
// + "User: <name>" presets and Save / Delete actions, A / ">"
// copy / B buttons (">" is ASCII on purpose: U+2192 showed as
// "..." in Studio One; width 28 px), version label bottom-right
// taken from the project version. Instrument layout: model
// buttons, signal-flow knob rows, OUTPUT bottom-right, no ON
// checkbox (instrument rule, 2026-12-12).

// Preset menu trigger - a plain juce::Button, NOT a ComboBox.
// Why: re-selecting the currently shown preset must re-apply
// it, but a stock ComboBox never fires onChange for an
// unchanged id (setSelectedId suppresses the notification).
// ReviDrum V v1.2.1 first worked around that by overriding
// ComboBox::showPopup() to show the editor's own PopupMenu -
// which introduced a worse bug: every route to a ComboBox
// menu funnels through ComboBox::showPopupIfNotActive(),
// which latches the private menuActive flag and only calls
// showPopup() while it is false; only the STOCK showPopup
// clears the latch (finished callback -> hidePopup()), so the
// override left menuActive true forever and the menu opened
// exactly once. Corrected in ReviDrum V v1.2.2: the trigger is
// a button carrying NO popup state - every click fires
// onClick, the editor shows its own PopupMenu (which reports
// EVERY chosen id, including the current preset, and 0 on
// dismiss), and the processor half (requestPresetReapply())
// makes the re-apply land. Keep the two halves together, and
// do not "simplify" this back into a ComboBox.
class PresetMenuButton final : public juce::Button
{
public:
    PresetMenuButton() : juce::Button ({}) {}
    void setDisplayedText (const juce::String& text) { displayedText = text; repaint(); }
    juce::String getDisplayedText() const { return displayedText; }
    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        auto bounds = getLocalBounds().toFloat();
        g.setColour (juce::Colour (0xff3a2a1a));
        g.fillRoundedRectangle (bounds, 3.0f);
        g.setColour (juce::Colour (0xff8a6d3b));
        g.drawRoundedRectangle (bounds.reduced (0.5f), 3.0f, 1.0f);
        const float arrowW = 26.0f;
        g.setColour (highlighted || down ? juce::Colour (0xffd4a94e) : juce::Colour (0xffb08d57));
        juce::Path arrow;
        const float cx = bounds.getRight() - arrowW * 0.5f, cy = bounds.getCentreY();
        arrow.addTriangle (cx - 5.0f, cy - 3.0f, cx + 5.0f, cy - 3.0f, cx, cy + 4.0f);
        g.fillPath (arrow);
        g.setColour (juce::Colours::whitesmoke);
        g.setFont (juce::FontOptions (13.5f));
        g.drawText (displayedText, getLocalBounds().withWidth ((int) (bounds.getWidth() - arrowW - 4)).reduced (8, 0),
                    juce::Justification::centredLeft, true);
    }
private:
    juce::String displayedText;
};

class ReviModalAudioProcessorEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit ReviModalAudioProcessorEditor (ReviModalAudioProcessor& processor);
    ~ReviModalAudioProcessorEditor() override;
    void paint (juce::Graphics& g) override;
    void resized() override;
    // Applies one preset-menu choice (factory / user / Save /
    // Delete item id, same ids as the menu carries). Called by
    // the editor's popup-result handler; public so the test
    // harness can drive the exact menu path headlessly.
    void applyPresetMenuChoice (int itemId);
    // The preset menu path: the trigger button's onClick calls
    // openPresetMenu() and nothing else (no latched state, so
    // it works on every click); the async result lands in
    // handlePresetMenuResult() (0 = dismissed, change nothing).
    // Public, with a presenter test hook, so the headless
    // tests can verify the menu opens repeatedly - copy the
    // ReviDrum V v1.2.2 test pattern for new plugins.
    void openPresetMenu();
    void handlePresetMenuResult (int result);
    // Refreshes the preset trigger text, including the
    // "modified" asterisk (v1.0.2 in ReviModal): while the
    // current settings differ from the loaded preset, the
    // name is shown with " *" appended. Called by the editor
    // timer (so knob edits, A/B switches and host automation
    // all track) and public so the headless tests can drive
    // the exact display path.
    void refreshPresetSelectionDisplay();
    // Refreshes the user preset name list and the display;
    // called after Save / Delete. Public for the test harness.
    void rebuildPresetMenu();
    juce::String getPresetDisplayText() const { return presetBox.getDisplayedText(); }
    int getPresetMenuOpenCount() const noexcept { return presetMenuOpenCount; }
    using PresetMenuPresenter = std::function<void (juce::PopupMenu, std::function<void (int)>)>;
    void setPresetMenuPresenter (PresetMenuPresenter presenter) { presetMenuPresenter = std::move (presenter); }
private:
    void timerCallback() override;
    void setupRotarySlider (juce::Slider& slider, juce::Label& label, const juce::String& name);
    int currentPresetMenuId();
    void saveUserPresetFlow(); void deleteUserPresetFlow(); void updateABButtons();
    void updateModelButtons();
    ReviModalAudioProcessor& audioProcessor;
    juce::Label titleLabel, presetLabel, versionLabel;
    PresetMenuButton presetBox;
    int displayedPresetId = 0;
    int presetMenuOpenCount = 0;
    PresetMenuPresenter presetMenuPresenter;
    juce::TextButton abButtonA { "A" }, abCopyButton, abButtonB { "B" };
    juce::TextButton panicButton { "PANIC" };
    // Voice-count readout (v1.0.6) in the free middle of the
    // selector row: "Voices n / 32   Peak p   Steals s".
    // A button so a click resets peak / steals for a fresh
    // measurement passage.
    juce::TextButton voicesButton;
    juce::String lastVoicesText;
    void updateVoicesDisplay();
    juce::StringArray userPresetNames;
    juce::StringArray factoryPresetNames; // read from the preset parameter
    juce::String currentUserPresetName;
    // Reference values of the displayed preset, for the
    // "modified" asterisk comparison. Reloaded whenever the
    // displayed preset (or user preset name) changes, and
    // invalidated by rebuildPresetMenu() so saving over the
    // current user preset refreshes it.
    keisoplug::ParameterSnapshot presetReference;
    int presetReferenceId = -1;
    juce::String presetReferenceUserName;
    bool presetReferenceValid = false;
    std::array<juce::TextButton, 8> modelButtons;
    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    struct Knob
    {
        juce::Slider slider;
        juce::Label label;
        std::unique_ptr<SliderAttachment> attachment;
    };
    // Signal-flow order: row A excitation + resonator, row B
    // damper onwards with OUTPUT at the bottom-right end.
    enum KnobIndex { kMallet, kStrike, kNoise, kDecay, kDamping, kBody,
                     kDamper, kPickup, kTremRate, kTremDepth, kWidth,
                     kVelSens, kOutput, numKnobs };
    std::array<Knob, numKnobs> knobs;
    // PROTOTYPE panel (v1.0.4, temporary): contact vs tone
    // level / attack knobs in a strip added on the right;
    // the existing layout is untouched. Remove together with
    // the proto* parameters once the attack balance settles.
    juce::Label protoHeadingLabel, protoNoteLabel;
    enum ProtoKnobIndex { kProtoContactLevel, kProtoContactAttack,
                          kProtoToneLevel, kProtoToneAttack, numProtoKnobs };
    std::array<Knob, numProtoKnobs> protoKnobs;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ReviModalAudioProcessorEditor)
};
