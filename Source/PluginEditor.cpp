#include "PluginProcessor.h"
#include "PluginEditor.h"
// Layout budget - VERIFY ARITHMETICALLY before every build (FM Synth
// lesson: a knob row once overflowed the window by ~140 px).
// Window 820x460, padding 16 -> inner 788 wide, y 16..444 (428 high):
//  title 30 + gap6 + selector 28 + gap8 + model buttons 32 + gap12
//  + rowA 150 (label20+slider130) + gap10 + rowB 150
//  = 426 <= 428, leaving 2 px spare; the version label sits in the
//  bottom-right corner strip (y 444..458), below rowB (ends y 442).
//  Selector row: Preset label 56+6 + trigger 230 = 292 from the
//  left; PANIC 70 + gap8 + B26+4+copy28+4+A26 = 166 from the
//  right; 292+166 = 458 <= 788. The free middle (x 308..638
//  in window coords) carries the v1.0.6 voice-count readout
//  (290 wide at x 328), so no existing control moves.
//  Model row: 8 buttons x 94 + 7 gaps x 5 = 752+35 = 787 <= 788.
//  RowA: 6 knobs x 131 = 786 <= 788 (2 px spare).
//  RowB: 7 knobs x 112 = 784 <= 788 (4 px spare); OUTPUT is the
//  last (rightmost) knob = bottom-right (user rule 2026-12-27).
//  v1.0.4 PROTOTYPE panel (temporary): window widened to
//  1004x460, existing 820-wide layout untouched at the left.
//  Panel x 820..1004 (184 wide): heading + note + 2x2 knobs
//  (2 cols x 84 = 168, x 828..996), version label bottom-right
//  of the whole window.
namespace
{
const char* const knobNames[] = { "MALLET", "STRIKE", "NOISE", "DECAY",
                                  "DAMPING", "BODY", "DAMPER", "PICKUP",
                                  "TREM RATE", "TREM DEPTH", "WIDTH",
                                  "VEL SENS", "OUTPUT" };
const char* const knobParamIDs[] = {
    ReviModalAudioProcessor::malletParameterID,
    ReviModalAudioProcessor::strikeParameterID,
    ReviModalAudioProcessor::noiseParameterID,
    ReviModalAudioProcessor::decayParameterID,
    ReviModalAudioProcessor::dampingParameterID,
    ReviModalAudioProcessor::bodyParameterID,
    ReviModalAudioProcessor::damperParameterID,
    ReviModalAudioProcessor::pickupParameterID,
    ReviModalAudioProcessor::tremRateParameterID,
    ReviModalAudioProcessor::tremDepthParameterID,
    ReviModalAudioProcessor::widthParameterID,
    ReviModalAudioProcessor::velSensParameterID,
    ReviModalAudioProcessor::outputParameterID };
const char* const protoKnobNames[] = { "CONTACT LV", "CONTACT ATK",
                                       "TONE LV", "TONE ATK" };
const char* const protoKnobParamIDs[] = {
    ReviModalAudioProcessor::protoContactLevelParameterID,
    ReviModalAudioProcessor::protoContactAttackParameterID,
    ReviModalAudioProcessor::protoToneLevelParameterID,
    ReviModalAudioProcessor::protoToneAttackParameterID };
const char* const modelButtonNames[] = { "TINE", "REED", "MARIMBA", "VIBRA",
                                         "KALIMBA", "MUSIC BOX", "GLOCK", "BELL" };
const char* const modelFullNames[] = { "Tine Piano", "Reed Piano", "Marimba",
                                       "Vibraphone", "Kalimba", "Music Box",
                                       "Glockenspiel", "Tubular Bell" };
} // namespace

ReviModalAudioProcessorEditor::ReviModalAudioProcessorEditor (ReviModalAudioProcessor& p)
    : AudioProcessorEditor (&p), audioProcessor (p)
{
    auto& apvts = audioProcessor.getValueTreeState();
    // Factory preset names come from the preset parameter itself, so
    // the menu can never drift from the processor's list.
    if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (apvts.getParameter (ReviModalAudioProcessor::presetParameterID)))
        factoryPresetNames = choice->choices;
    titleLabel.setText (JucePlugin_Name, juce::dontSendNotification);
    titleLabel.setFont (juce::FontOptions (22.0f, juce::Font::bold));
    titleLabel.setColour (juce::Label::textColourId, juce::Colour (0xffe8d5ae));
    titleLabel.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (titleLabel);
    presetLabel.setText ("Preset", juce::dontSendNotification);
    presetLabel.setColour (juce::Label::textColourId, juce::Colours::lightgrey);
    presetLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (presetLabel);
    addAndMakeVisible (presetBox);
    rebuildPresetMenu();
    // The preset trigger is a plain button (see PresetMenuButton
    // in the header): onClick -> openPresetMenu(), no latched
    // popup state anywhere, so the menu opens on every click.
    presetBox.onClick = [this] { openPresetMenu(); };
    for (auto* b : { &abButtonA, &abButtonB })
    {
        b->setColour (juce::TextButton::buttonColourId, juce::Colour (0xff3a2a1a));
        b->setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffc9a227));
        b->setColour (juce::TextButton::textColourOffId, juce::Colours::lightgrey);
        b->setColour (juce::TextButton::textColourOnId, juce::Colour (0xff1a1208));
        addAndMakeVisible (*b);
    }
    abButtonA.onClick = [this] { audioProcessor.setActiveABSlot (0); updateABButtons(); refreshPresetSelectionDisplay(); };
    abButtonB.onClick = [this] { audioProcessor.setActiveABSlot (1); updateABButtons(); refreshPresetSelectionDisplay(); };
    // ">" ASCII at 28 px wide - do NOT change back to U+2192: it
    // rendered as "..." in Studio One (ReviComp 2A bug, fixed v1.0.1).
    abCopyButton.setButtonText (">");
    abCopyButton.setTitle ("Copy A to B"); abCopyButton.setTooltip ("Copy A to B");
    abCopyButton.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff3a2a1a));
    abCopyButton.setColour (juce::TextButton::textColourOffId, juce::Colours::lightgrey);
    abCopyButton.onClick = [this] { audioProcessor.copyABSlotAToB(); updateABButtons(); };
    addAndMakeVisible (abCopyButton);
    updateABButtons();
    panicButton.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff5a2a22));
    panicButton.setColour (juce::TextButton::textColourOffId, juce::Colours::whitesmoke);
    panicButton.setTooltip ("Stop all voices");
    panicButton.onClick = [this] { audioProcessor.panic(); };
    addAndMakeVisible (panicButton);
    // Voice-count readout (v1.0.6): current / max, peak since
    // the last reset, and how many voices had to be stolen.
    // Steals > 0 is the direct evidence that polyphony ran
    // out. Clicking resets peak and steals.
    voicesButton.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff241809));
    voicesButton.setColour (juce::TextButton::textColourOffId, juce::Colour (0xffe8d5ae));
    voicesButton.setTooltip ("Active voices / maximum, peak, and stolen voices. Click to reset peak and steals.");
    voicesButton.onClick = [this] { audioProcessor.resetVoiceDiagnostics(); updateVoicesDisplay(); };
    addAndMakeVisible (voicesButton);
    updateVoicesDisplay();
    for (int i = 0; i < 8; ++i)
    {
        auto& b = modelButtons[(size_t) i];
        b.setButtonText (modelButtonNames[i]);
        b.setTooltip (modelFullNames[i]);
        b.setClickingTogglesState (false);
        b.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff3a2a1a));
        b.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffc9a227));
        b.setColour (juce::TextButton::textColourOffId, juce::Colours::lightgrey);
        b.setColour (juce::TextButton::textColourOnId, juce::Colour (0xff1a1208));
        b.onClick = [this, i]
        {
            if (auto* param = audioProcessor.getValueTreeState().getParameter (ReviModalAudioProcessor::modelParameterID))
            { param->beginChangeGesture(); param->setValueNotifyingHost (param->convertTo0to1 ((float) i)); param->endChangeGesture(); }
            updateModelButtons();
            refreshPresetSelectionDisplay();
        };
        addAndMakeVisible (b);
    }
    updateModelButtons();
    for (int i = 0; i < numKnobs; ++i)
    {
        setupRotarySlider (knobs[(size_t) i].slider, knobs[(size_t) i].label, knobNames[i]);
        knobs[(size_t) i].attachment = std::make_unique<SliderAttachment> (apvts, knobParamIDs[i], knobs[(size_t) i].slider);
    }
    // PROTOTYPE panel (temporary, v1.0.4).
    protoHeadingLabel.setText ("PROTOTYPE", juce::dontSendNotification);
    protoHeadingLabel.setFont (juce::FontOptions (14.0f, juce::Font::bold));
    protoHeadingLabel.setColour (juce::Label::textColourId, juce::Colour (0xffd4a94e));
    protoHeadingLabel.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (protoHeadingLabel);
    protoNoteLabel.setText ("temporary trial controls", juce::dontSendNotification);
    protoNoteLabel.setFont (juce::FontOptions (10.5f));
    protoNoteLabel.setColour (juce::Label::textColourId, juce::Colours::grey);
    protoNoteLabel.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (protoNoteLabel);
    for (int i = 0; i < numProtoKnobs; ++i)
    {
        setupRotarySlider (protoKnobs[(size_t) i].slider, protoKnobs[(size_t) i].label, protoKnobNames[i]);
        protoKnobs[(size_t) i].label.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        protoKnobs[(size_t) i].attachment = std::make_unique<SliderAttachment> (apvts, protoKnobParamIDs[i], protoKnobs[(size_t) i].slider);
    }
    versionLabel.setText ("v" + juce::String (ProjectInfo::versionString), juce::dontSendNotification);
    versionLabel.setFont (juce::FontOptions (11.0f));
    versionLabel.setJustificationType (juce::Justification::bottomRight);
    versionLabel.setColour (juce::Label::textColourId, juce::Colours::grey);
    addAndMakeVisible (versionLabel);
    setSize (1004, 460);
    startTimerHz (15);
}
ReviModalAudioProcessorEditor::~ReviModalAudioProcessorEditor() { stopTimer(); }
void ReviModalAudioProcessorEditor::setupRotarySlider (juce::Slider& slider, juce::Label& label, const juce::String& name)
{
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 84, 18);
    slider.setColour (juce::Slider::rotarySliderFillColourId, juce::Colour (0xffd4a94e));
    slider.setColour (juce::Slider::rotarySliderOutlineColourId, juce::Colour (0xff4a3826));
    slider.setColour (juce::Slider::thumbColourId, juce::Colours::whitesmoke);
    slider.setColour (juce::Slider::textBoxTextColourId, juce::Colours::lightgrey);
    slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    addAndMakeVisible (slider);
    label.setText (name, juce::dontSendNotification);
    label.setFont (juce::FontOptions (12.0f, juce::Font::bold));
    label.setColour (juce::Label::textColourId, juce::Colour (0xffe8d5ae));
    label.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (label);
}
void ReviModalAudioProcessorEditor::updateModelButtons()
{
    const int model = (int) audioProcessor.getValueTreeState()
                          .getRawParameterValue (ReviModalAudioProcessor::modelParameterID)->load();
    for (int i = 0; i < 8; ++i)
        if (modelButtons[(size_t) i].getToggleState() != (i == model))
            modelButtons[(size_t) i].setToggleState (i == model, juce::dontSendNotification);
}
void ReviModalAudioProcessorEditor::updateVoicesDisplay()
{
    const int current = audioProcessor.getActiveVoiceCount();
    const int peak = audioProcessor.getPeakVoiceCount();
    const int steals = audioProcessor.getVoiceStealCount();
    const auto text = "Voices " + juce::String (current)
                    + " / " + juce::String (ReviModalAudioProcessor::maxVoices)
                    + "    Peak " + juce::String (peak)
                    + "    Steals " + juce::String (steals);
    if (text != lastVoicesText)
    {
        lastVoicesText = text;
        voicesButton.setButtonText (text);
        // At the cap (or after any steal) the readout turns
        // amber-red so running out is visible at a glance.
        voicesButton.setColour (juce::TextButton::textColourOffId,
                                (current >= ReviModalAudioProcessor::maxVoices || steals > 0)
                                    ? juce::Colour (0xffff9a66)
                                    : juce::Colour (0xffe8d5ae));
    }
}
void ReviModalAudioProcessorEditor::timerCallback()
{
    updateVoicesDisplay();
    updateABButtons();
    updateModelButtons();
    // Always refresh: the modified asterisk must track knob
    // edits and host automation for user presets as well as
    // factory presets (the refresh only repaints on change).
    refreshPresetSelectionDisplay();
}
namespace { constexpr int userPresetIdBase = 1000; constexpr int saveActionId = 9001; constexpr int deleteActionId = 9002; }
void ReviModalAudioProcessorEditor::openPresetMenu()
{
    // The editor's own preset menu, with the currently shown
    // item ticked. A PopupMenu reports every chosen id -
    // including the currently shown preset - and reports 0 when
    // dismissed, so re-selecting applies and cancelling changes
    // nothing. Reached from a plain button click with no
    // ComboBox menuActive latch in between (see the header), so
    // it runs on every click, indefinitely.
    juce::PopupMenu menu;
    const int currentId = currentPresetMenuId();
    // Factory presets in category submenus (v1.0.1). Preset
    // numbering follows the menu order, so item ids are preset
    // index + 1 and program change PC0-39 matches; user presets
    // get their own submenu, Save/Delete stay at the top level.
    struct PresetCategory { const char* name; int first; int count; };
    static const PresetCategory categories[] = {
        { "E.Piano",       0,  21 },
        { "Marimba",       21, 4 },
        { "Vibraphone",    25, 3 },
        { "Kalimba",       28, 3 },
        { "Music Box",     31, 3 },
        { "Glockenspiel",  34, 3 },
        { "Tubular Bell",  37, 3 },
    };
    for (const auto& category : categories)
    {
        juce::PopupMenu sub;
        for (int k = 0; k < category.count; ++k)
        {
            const int i = category.first + k;
            if (i < factoryPresetNames.size())
                sub.addItem (i + 1, factoryPresetNames[i], true, currentId == i + 1);
        }
        menu.addSubMenu (category.name, sub);
    }
    if (! userPresetNames.isEmpty())
    {
        juce::PopupMenu sub;
        for (int i = 0; i < userPresetNames.size(); ++i)
            sub.addItem (userPresetIdBase + i, "User: " + userPresetNames[i], true, currentId == userPresetIdBase + i);
        menu.addSubMenu ("User Presets", sub);
    }
    menu.addSeparator();
    menu.addItem (saveActionId, "Save Current as User Preset...");
    menu.addItem (deleteActionId, "Delete User Preset...");
    ++presetMenuOpenCount;
    juce::Component::SafePointer<ReviModalAudioProcessorEditor> safeThis (this);
    auto callback = [safeThis] (int result)
    {
        if (auto* self = safeThis.getComponent())
            self->handlePresetMenuResult (result);
    };
    if (presetMenuPresenter != nullptr)
        presetMenuPresenter (menu, callback);   // test hook only
    else
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&presetBox), callback);
}
void ReviModalAudioProcessorEditor::handlePresetMenuResult (int result)
{
    if (result == 0) return;   // dismissed: change nothing
    displayedPresetId = result;
    applyPresetMenuChoice (result);
    refreshPresetSelectionDisplay();
}
int ReviModalAudioProcessorEditor::currentPresetMenuId()
{
    if (currentUserPresetName.isNotEmpty()) { const int idx = userPresetNames.indexOf (currentUserPresetName); if (idx >= 0) return userPresetIdBase + idx; currentUserPresetName.clear(); }
    const int fi = (int) audioProcessor.getValueTreeState().getRawParameterValue (ReviModalAudioProcessor::presetParameterID)->load();
    return juce::jlimit (0, factoryPresetNames.size() - 1, fi) + 1;
}
void ReviModalAudioProcessorEditor::rebuildPresetMenu()
{
    // The menu items live only in openPresetMenu()'s PopupMenu
    // (the trigger button holds no item list), so rebuilding
    // just refreshes the names and the display.
    userPresetNames = audioProcessor.getUserPresetNames();
    presetReferenceValid = false;   // a save may have replaced the file
    refreshPresetSelectionDisplay();
}
void ReviModalAudioProcessorEditor::refreshPresetSelectionDisplay()
{
    displayedPresetId = currentPresetMenuId();
    juce::String text;
    const bool isUserPreset = displayedPresetId >= userPresetIdBase
                              && displayedPresetId < userPresetIdBase + userPresetNames.size();
    if (isUserPreset)
        text = "User: " + userPresetNames[displayedPresetId - userPresetIdBase];
    else if (displayedPresetId >= 1 && displayedPresetId <= factoryPresetNames.size())
        text = factoryPresetNames[displayedPresetId - 1];
    // Modified asterisk: compare the live settings against the
    // displayed preset's reference values. The reference is
    // reloaded only when the displayed preset changes; the
    // comparison itself runs every timer tick, so returning a
    // knob to its preset value clears the asterisk again.
    if (! presetReferenceValid || presetReferenceId != displayedPresetId
        || presetReferenceUserName != currentUserPresetName)
    {
        presetReferenceId = displayedPresetId;
        presetReferenceUserName = currentUserPresetName;
        if (isUserPreset)
            presetReferenceValid = audioProcessor.getUserPresetReference (currentUserPresetName, presetReference);
        else if (displayedPresetId >= 1 && displayedPresetId <= factoryPresetNames.size())
        {
            presetReference = audioProcessor.getFactoryPresetReference (displayedPresetId - 1);
            presetReferenceValid = true;
        }
        else
            presetReferenceValid = false;
    }
    if (text.isNotEmpty() && presetReferenceValid
        && ! audioProcessor.currentSettingsMatchReference (presetReference))
        text += " *";
    if (presetBox.getDisplayedText() != text)
        presetBox.setDisplayedText (text);
}
void ReviModalAudioProcessorEditor::applyPresetMenuChoice (int id)
{
    if (id >= 1 && id <= factoryPresetNames.size()) { currentUserPresetName.clear(); if (auto* param = audioProcessor.getValueTreeState().getParameter (ReviModalAudioProcessor::presetParameterID)) { param->beginChangeGesture(); param->setValueNotifyingHost (param->convertTo0to1 ((float) (id - 1))); param->endChangeGesture(); audioProcessor.requestPresetReapply (id - 1); } return; }
    // The requestPresetReapply() call above matters: if this
    // preset was already current, setting the parameter changed
    // nothing, so the processor's change poll would never
    // re-apply it. When the value DID change, the request is
    // harmless - the poll applies the preset exactly once
    // either way.
    if (id >= userPresetIdBase && id < userPresetIdBase + userPresetNames.size()) { const auto name = userPresetNames[id - userPresetIdBase]; if (audioProcessor.loadUserPreset (name)) currentUserPresetName = name; presetReferenceValid = false; refreshPresetSelectionDisplay(); return; }
    if (id == saveActionId) { saveUserPresetFlow(); return; }
    if (id == deleteActionId) { deleteUserPresetFlow(); return; }
}
void ReviModalAudioProcessorEditor::saveUserPresetFlow()
{
    auto* window = new juce::AlertWindow ("Save User Preset", "Enter a name for the current settings:", juce::AlertWindow::NoIcon);
    window->addTextEditor ("name", currentUserPresetName);
    window->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    window->enterModalState (true, juce::ModalCallbackFunction::create ([this, window] (int result)
    {
        if (result != 1) { refreshPresetSelectionDisplay(); return; }
        const auto name = keisoplug::sanitiseUserPresetName (window->getTextEditorContents ("name"));
        if (name.isEmpty()) { refreshPresetSelectionDisplay(); return; }
        auto doSave = [this, name] { if (audioProcessor.saveUserPreset (name)) currentUserPresetName = name; rebuildPresetMenu(); };
        if (audioProcessor.userPresetExists (name) && name != currentUserPresetName)
            juce::AlertWindow::showOkCancelBox (juce::AlertWindow::QuestionIcon, "Overwrite User Preset?", "A user preset named \"" + name + "\" already exists. Overwrite it?", "Overwrite", "Cancel", nullptr, juce::ModalCallbackFunction::create ([this, doSave] (int c) { if (c == 1) doSave(); else refreshPresetSelectionDisplay(); }));
        else doSave();
    }), true);
}
void ReviModalAudioProcessorEditor::deleteUserPresetFlow()
{
    if (userPresetNames.isEmpty()) { juce::AlertWindow::showMessageBoxAsync (juce::AlertWindow::InfoIcon, "Delete User Preset", "There are no user presets to delete."); refreshPresetSelectionDisplay(); return; }
    auto* window = new juce::AlertWindow ("Delete User Preset", "Choose the user preset to delete:", juce::AlertWindow::NoIcon);
    window->addComboBox ("presetList", userPresetNames);
    if (currentUserPresetName.isNotEmpty()) if (auto* box = window->getComboBoxComponent ("presetList")) box->setSelectedItemIndex (userPresetNames.indexOf (currentUserPresetName), juce::dontSendNotification);
    window->addButton ("Delete", 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    window->enterModalState (true, juce::ModalCallbackFunction::create ([this, window] (int result)
    {
        if (result != 1) { refreshPresetSelectionDisplay(); return; }
        juce::String name;
        if (auto* box = window->getComboBoxComponent ("presetList")) { const int idx = box->getSelectedItemIndex(); if (idx >= 0 && idx < userPresetNames.size()) name = userPresetNames[idx]; }
        if (name.isEmpty()) { refreshPresetSelectionDisplay(); return; }
        juce::AlertWindow::showOkCancelBox (juce::AlertWindow::WarningIcon, "Delete User Preset?", "Delete the user preset \"" + name + "\"? This cannot be undone.", "Delete", "Cancel", nullptr, juce::ModalCallbackFunction::create ([this, name] (int c) { if (c == 1) { audioProcessor.deleteUserPreset (name); if (currentUserPresetName == name) currentUserPresetName.clear(); } rebuildPresetMenu(); }));
    }), true);
}
void ReviModalAudioProcessorEditor::updateABButtons()
{
    const bool aActive = audioProcessor.getActiveABSlot() == 0;
    if (abButtonA.getToggleState() != aActive) abButtonA.setToggleState (aActive, juce::dontSendNotification);
    if (abButtonB.getToggleState() == aActive) abButtonB.setToggleState (! aActive, juce::dontSendNotification);
}
void ReviModalAudioProcessorEditor::paint (juce::Graphics& g)
{
    // Dark walnut panel with a brass accent line under the title.
    juce::ColourGradient grad (juce::Colour (0xff2a1d12), 0.0f, 0.0f,
                               juce::Colour (0xff17100b), 0.0f, (float) getHeight(), false);
    g.setGradientFill (grad);
    g.fillAll();
    g.setColour (juce::Colour (0xff8a6d3b));
    g.fillRect (16, 48, 788, 1);
    // PROTOTYPE panel strip (temporary, v1.0.4): slightly
    // darker ground with a brass divider, so it reads as an
    // add-on rather than part of the settled layout.
    g.setColour (juce::Colour (0x66000000));
    g.fillRect (820, 0, getWidth() - 820, getHeight());
    g.setColour (juce::Colour (0xff8a6d3b));
    g.fillRect (812, 16, 1, getHeight() - 32);
}
void ReviModalAudioProcessorEditor::resized()
{
    auto area = juce::Rectangle<int> (16, 16, 788, 428); // original layout, untouched
    titleLabel.setBounds (area.removeFromTop (30)); area.removeFromTop (6);
    auto selectorRow = area.removeFromTop (28);
    panicButton.setBounds (selectorRow.removeFromRight (70)); selectorRow.removeFromRight (8);
    abButtonB.setBounds (selectorRow.removeFromRight (26)); selectorRow.removeFromRight (4);
    abCopyButton.setBounds (selectorRow.removeFromRight (28)); selectorRow.removeFromRight (4);
    abButtonA.setBounds (selectorRow.removeFromRight (26));
    presetLabel.setBounds (selectorRow.removeFromLeft (56)); selectorRow.removeFromLeft (6);
    presetBox.setBounds (selectorRow.removeFromLeft (230));
    // Voice readout in the free middle of the selector row
    // (window x 328..618; A button starts at 638).
    voicesButton.setBounds (328, 52, 290, 28);
    area.removeFromTop (8);
    auto modelRow = area.removeFromTop (32);
    for (int i = 0; i < 8; ++i)
    {
        modelButtons[(size_t) i].setBounds (modelRow.removeFromLeft (94));
        if (i < 7) modelRow.removeFromLeft (5);
    }
    area.removeFromTop (12);
    auto rowA = area.removeFromTop (150);
    for (int i = 0; i < 6; ++i)
    {
        auto col = rowA.removeFromLeft (131);
        knobs[(size_t) i].label.setBounds (col.removeFromTop (20));
        knobs[(size_t) i].slider.setBounds (col.removeFromTop (130));
    }
    area.removeFromTop (10);
    auto rowB = area.removeFromTop (150);
    for (int i = 6; i < numKnobs; ++i)
    {
        auto col = rowB.removeFromLeft (112);
        knobs[(size_t) i].label.setBounds (col.removeFromTop (20));
        knobs[(size_t) i].slider.setBounds (col.removeFromTop (130));
    }
    // PROTOTYPE panel: x 828..996, heading + note + 2x2 knobs.
    protoHeadingLabel.setBounds (828, 16, 168, 24);
    protoNoteLabel.setBounds (828, 40, 168, 16);
    for (int i = 0; i < numProtoKnobs; ++i)
    {
        const int colX = 828 + (i % 2) * 84;
        const int rowY = 64 + (i / 2) * 150;
        protoKnobs[(size_t) i].label.setBounds (colX, rowY, 84, 20);
        protoKnobs[(size_t) i].slider.setBounds (colX, rowY + 20, 84, 130);
    }
    versionLabel.setBounds (getWidth() - 8 - 70, getHeight() - 16, 70, 14);
}
