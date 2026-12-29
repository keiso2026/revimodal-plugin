#include "PluginProcessor.h"
#include "PluginEditor.h"

// =====================================================================
// ReviModal processor. Template common code (snapshots, A/B, state,
// preset re-selection fix) plus the instrument parts: parameter
// layout, factory preset values, sample-accurate MIDI handling.
// No bypass / Mix: this is an instrument (SPEC.md section 3).
// =====================================================================

ReviModalAudioProcessor::ReviModalAudioProcessor()
 : AudioProcessor(BusesProperties().withOutput("Output",juce::AudioChannelSet::stereo(),true)),
   apvts(*this,nullptr,"Parameters",createParameterLayout())
{
 outputParameter=apvts.getRawParameterValue(outputParameterID);
 presetParameter=apvts.getRawParameterValue(presetParameterID);
 modelParameter=apvts.getRawParameterValue(modelParameterID);
 malletParameter=apvts.getRawParameterValue(malletParameterID);
 strikeParameter=apvts.getRawParameterValue(strikeParameterID);
 noiseParameter=apvts.getRawParameterValue(noiseParameterID);
 decayParameter=apvts.getRawParameterValue(decayParameterID);
 dampingParameter=apvts.getRawParameterValue(dampingParameterID);
 bodyParameter=apvts.getRawParameterValue(bodyParameterID);
 damperParameter=apvts.getRawParameterValue(damperParameterID);
 pickupParameter=apvts.getRawParameterValue(pickupParameterID);
 tremRateParameter=apvts.getRawParameterValue(tremRateParameterID);
 tremDepthParameter=apvts.getRawParameterValue(tremDepthParameterID);
 widthParameter=apvts.getRawParameterValue(widthParameterID);
 velSensParameter=apvts.getRawParameterValue(velSensParameterID);
 protoContactLevelParameter=apvts.getRawParameterValue(protoContactLevelParameterID);
 protoContactAttackParameter=apvts.getRawParameterValue(protoContactAttackParameterID);
 protoToneLevelParameter=apvts.getRawParameterValue(protoToneLevelParameterID);
 protoToneAttackParameter=apvts.getRawParameterValue(protoToneAttackParameterID);
 refreshUserPresetCache();
}
ReviModalAudioProcessor::~ReviModalAudioProcessor()=default;

juce::AudioProcessorValueTreeState::ParameterLayout ReviModalAudioProcessor::createParameterLayout()
{
 juce::AudioProcessorValueTreeState::ParameterLayout layout;
 auto pct=juce::AudioParameterFloatAttributes().withLabel("%").withStringFromValueFunction([](float v,int){return juce::String((int)std::lround(v))+" %";});
 auto plain=juce::AudioParameterFloatAttributes().withStringFromValueFunction([](float v,int){return juce::String((int)std::lround(v));});
 auto addPct=[&](const char* id,const char* name,float def){
   layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{id,1},name,juce::NormalisableRange<float>(0.0f,100.0f,0.5f),def,pct)); };
 // Signal-flow order (SPEC.md section 4).
 layout.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{modelParameterID,1},"Model",juce::StringArray{
   "Tine Piano","Reed Piano","Marimba","Vibraphone","Kalimba","Music Box","Glockenspiel","Tubular Bell"},0));
 addPct(malletParameterID,"Mallet",50.0f);
 addPct(strikeParameterID,"Strike",30.0f);
 addPct(noiseParameterID,"Noise",12.5f);
 layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{decayParameterID,1},"Decay",juce::NormalisableRange<float>(25.0f,200.0f,1.0f),100.0f,pct));
 addPct(dampingParameterID,"Damping",50.0f);
 addPct(bodyParameterID,"Body",50.0f);
 addPct(damperParameterID,"Damper",60.0f);
 addPct(pickupParameterID,"Pickup",40.0f);
 layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{tremRateParameterID,1},"Trem Rate",juce::NormalisableRange<float>(0.1f,10.0f,0.1f),4.5f,
   juce::AudioParameterFloatAttributes().withLabel("Hz").withStringFromValueFunction([](float v,int){return juce::String(v,1)+" Hz";})));
 addPct(tremDepthParameterID,"Trem Depth",0.0f);
 addPct(widthParameterID,"Width",50.0f);
 addPct(velSensParameterID,"Vel Sens",70.0f);
 juce::ignoreUnused(plain);
 layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{outputParameterID,1},"Output",juce::NormalisableRange<float>(-24.0f,12.0f,0.1f),0.0f,
   juce::AudioParameterFloatAttributes().withLabel("dB").withStringFromValueFunction([](float v,int){return juce::String(v,1)+" dB";})));
 // PROTOTYPE parameters (v1.0.4, temporary): contact (strike)
 // vs tone (ring) level and attack time, for balancing the
 // attack by ear during the trial phase. Excluded from
 // presets / A/B / the modified asterisk, like Output; may
 // be removed once the values settle.
 auto dbAttr=juce::AudioParameterFloatAttributes().withLabel("dB").withStringFromValueFunction([](float v,int){return juce::String(v,1)+" dB";});
 auto msAttr=juce::AudioParameterFloatAttributes().withLabel("ms").withStringFromValueFunction([](float v,int){return juce::String(v,1)+" ms";});
 layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{protoContactLevelParameterID,1},"Contact Level",juce::NormalisableRange<float>(-40.0f,6.0f,0.1f),-12.0f,dbAttr));
 layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{protoContactAttackParameterID,1},"Contact Attack",juce::NormalisableRange<float>(0.1f,20.0f,0.1f),8.0f,msAttr));
 layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{protoToneLevelParameterID,1},"Tone Level",juce::NormalisableRange<float>(-12.0f,6.0f,0.1f),0.0f,dbAttr));
 layout.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{protoToneAttackParameterID,1},"Tone Attack",juce::NormalisableRange<float>(0.1f,20.0f,0.1f),8.0f,msAttr));
 // Factory preset selector. The editor reads these names back from
 // this parameter, so this list is the single source of truth.
 layout.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{presetParameterID,1},"Preset",juce::StringArray{
   "001: Stage", "002: Soft Stage", "003: Bark Stage", "004: Tremolo Stage",
   "005: Stage 73", "006: Stage Mark I", "007: Bell Stage", "008: Mellow Stage",
   "009: Suitcase 73", "010: Grand CP", "011: DX Bell", "012: Vintage",
   "013: Warm Vintage", "014: Vintage W200", "015: Vintage W200 Tremolo", "016: Vintage W140",
   "017: Growl Vintage", "018: Soft Vintage", "019: Sticky Reed", "020: Funk Clav",
   "021: Bright Harpsi", "022: Marimba", "023: Soft Marimba", "024: Bright Marimba",
   "025: Deep Marimba", "026: Vibraphone", "027: Slow Motor Vibraphone", "028: Dry Vibraphone",
   "029: Kalimba", "030: Soft Kalimba", "031: Bright Kalimba", "032: Music Box",
   "033: Old Music Box", "034: Crystal Music Box", "035: Glockenspiel", "036: Dark Bars",
   "037: Bright Glockenspiel", "038: Tubular Bell", "039: Deep Tubular Bell", "040: Bright Tubular Bell",
 },0));
 return layout;
}

void ReviModalAudioProcessor::setParameterValue(const char* id,float v){ if(auto* p=apvts.getParameter(id)) p->setValueNotifyingHost(p->convertTo0to1(v)); }

// Snapshots cover EVERY parameter except the preset selector and
// Output (SPEC.md: Output is outside presets and A/B).
keisoplug::ParameterSnapshot ReviModalAudioProcessor::captureParameterSnapshot()
{
 keisoplug::ParameterSnapshot s; s.initialised=true;
 for(auto* p:getParameters()) if(auto* rp=dynamic_cast<juce::RangedAudioParameter*>(p))
 { if(rp->paramID==presetParameterID||rp->paramID==outputParameterID||isPrototypeParameterID(rp->paramID)) continue; s.values[rp->paramID]=rp->convertFrom0to1(rp->getValue()); }
 return s;
}
void ReviModalAudioProcessor::applyParameterSnapshot(const keisoplug::ParameterSnapshot& s)
{
 if(!s.initialised) return;
 for(auto* p:getParameters()) if(auto* rp=dynamic_cast<juce::RangedAudioParameter*>(p))
 { if(rp->paramID==outputParameterID||isPrototypeParameterID(rp->paramID)) continue; auto it=s.values.find(rp->paramID); if(it!=s.values.end()) rp->setValueNotifyingHost(rp->convertTo0to1(it->second)); }
}
void ReviModalAudioProcessor::setActiveABSlot(int slot){ slot=juce::jlimit(0,1,slot); if(slot==activeABSlot) return; auto cur=captureParameterSnapshot(); (activeABSlot==0?abSlotA:abSlotB)=cur; activeABSlot=slot; auto& inc=(slot==0?abSlotA:abSlotB); if(!inc.initialised) inc=cur; else applyParameterSnapshot(inc); }
void ReviModalAudioProcessor::copyABSlotAToB(){ if(activeABSlot==0||!abSlotA.initialised) abSlotA=captureParameterSnapshot(); abSlotB=abSlotA; }
bool ReviModalAudioProcessor::saveUserPreset(const juce::String& n){ const bool ok=keisoplug::saveUserPreset(n,captureParameterSnapshot()); if(ok) refreshUserPresetCache(); return ok; }
bool ReviModalAudioProcessor::loadUserPreset(const juce::String& n){ keisoplug::ParameterSnapshot s; if(!keisoplug::loadUserPreset(n,s)) return false; applyParameterSnapshot(s); return true; }
bool ReviModalAudioProcessor::deleteUserPreset(const juce::String& n){ const bool ok=keisoplug::deleteUserPreset(n); if(ok) refreshUserPresetCache(); return ok; }

void ReviModalAudioProcessor::refreshUserPresetCache()
{
 // Message thread only (constructor / save / delete): program
 // changes on the audio thread read this cache, never the disk.
 userPresetCache.clear();
 for(const auto& name:getUserPresetNames())
 { keisoplug::ParameterSnapshot s; if(keisoplug::loadUserPreset(name,s)) userPresetCache.push_back({name,s}); }
}

void ReviModalAudioProcessor::applyPresetIfChanged()
{
 const int p=(int)presetParameter->load(); if(lastPreset<0){lastPreset=p;pendingPresetReapply.exchange(-1);return;}
 // An explicit re-apply request for the current preset (the
 // editor's menu re-selection) applies it even though the
 // preset parameter value itself did not change. A request for
 // any other index is stale (the parameter moved on) and is
 // dropped; the normal change path below handles that case,
 // so a preset is still applied exactly once per change.
 const bool reapply = pendingPresetReapply.exchange(-1)==p;
 if(p==lastPreset && !reapply) return; lastPreset=p;
 applyFactoryPreset(p);
}
namespace
{
// Factory preset values, one row per preset in menu order.
// Column order matches factoryPresetParameterIDs below. The
// same table drives applyFactoryPreset() and the reference
// snapshot behind the editor's "modified" asterisk (v1.0.2),
// so the two can never drift apart.
struct FactoryPreset { float values[13]; };
const char* const factoryPresetParameterIDs[13] = {
 ReviModalAudioProcessor::modelParameterID,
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
 ReviModalAudioProcessor::velSensParameterID };
const FactoryPreset factoryPresets[ReviModalAudioProcessor::numFactoryPresets] = {
 // 40 factory presets in menu order (v1.0.1): program
 // change PC0-39 follows this order, user presets PC40+.
 // Stage = tine model, Vintage = reed model. Noise values
 // are at the halved v1.0.1 level (contact noise was too
 // grainy, especially into a reverb); range/DSP unchanged.
 // Columns: model, mallet, strike, noise, decay, damping,
 // body, damper, pickup, tremRate, tremDepth, width, velSens.
  {{0,50,30,12.5f,100,50,50,60,40,4.5f,0,50,70}},    // 001 Stage
  {{0,25,35,9,110,55,55,60,20,4.5f,0,45,75}},    // 002 Soft Stage
  {{0,78,25,17.5f,95,42,45,65,85,4.5f,0,55,80}},    // 003 Bark Stage
  {{0,52,30,11,115,50,52,60,45,3.8f,55,70,70}},    // 004 Tremolo Stage
  {{0,58,28,12.5f,105,46,48,62,50,4.5f,0,52,72}},    // 005 Stage 73
  {{0,42,34,10,108,58,56,66,26,4.5f,0,46,72}},    // 006 Stage Mark I
  {{0,82,22,15,100,40,42,58,65,4.5f,0,58,78}},    // 007 Bell Stage
  {{0,20,38,8,112,64,58,62,18,4.5f,0,44,76}},    // 008 Mellow Stage
  {{0,52,30,11,112,48,54,60,44,4.2f,68,78,70}},    // 009 Suitcase 73
  {{0,62,26,10,130,38,30,55,22,4.5f,0,56,74}},    // 010 Grand CP
  {{0,76,24,9,92,44,36,50,16,4.5f,0,60,80}},    // 011 DX Bell
  {{1,55,30,14,100,48,45,62,50,4.5f,0,50,72}},    // 012 Vintage
  {{1,32,38,9,110,60,58,60,28,3.5f,25,55,75}},    // 013 Warm Vintage
  {{1,68,27,16,96,44,42,64,78,4.5f,0,54,78}},    // 014 Vintage W200
  {{1,68,27,16,100,44,42,64,74,5.2f,58,62,78}},    // 015 Vintage W200 Tremolo
  {{1,48,32,12,104,52,52,62,48,4.8f,52,58,72}},    // 016 Vintage W140
  {{1,80,24,18,92,40,40,66,95,4.5f,0,56,82}},    // 017 Growl Vintage
  {{1,26,36,8,108,58,56,60,24,4.5f,0,48,76}},    // 018 Soft Vintage
  {{1,24,40,8,72,72,50,70,18,4.5f,0,42,74}},    // 019 Sticky Reed
  {{1,84,22,14,58,68,34,86,80,4.5f,0,50,84}},    // 020 Funk Clav
  {{0,78,20,12,78,46,32,40,14,4.5f,0,62,78}},    // 021 Bright Harpsi
  {{2,48,28,11,100,50,55,45,40,4.5f,0,55,72}},    // 022 Marimba
  {{2,22,35,7,80,58,60,45,40,4.5f,0,50,78}},    // 023 Soft Marimba
  {{2,72,24,13,96,42,48,45,40,4.5f,0,58,76}},    // 024 Bright Marimba
  {{2,34,34,9,128,54,66,48,40,4.5f,0,52,70}},    // 025 Deep Marimba
  {{3,45,30,8,120,45,58,70,40,4.2f,45,55,70}},    // 026 Vibraphone
  {{3,40,32,7,128,44,60,72,40,2.2f,55,58,70}},    // 027 Slow Motor Vibraphone
  {{3,52,28,9,84,56,48,78,40,4.2f,0,48,74}},    // 028 Dry Vibraphone
  {{4,55,40,17.5f,100,50,45,65,40,4.5f,0,60,75}},    // 029 Kalimba
  {{4,30,44,9,106,58,52,62,40,4.5f,0,54,78}},    // 030 Soft Kalimba
  {{4,74,34,15,94,42,40,66,40,4.5f,0,64,76}},    // 031 Bright Kalimba
  {{5,60,45,10,115,42,40,20,40,4.5f,0,65,65}},    // 032 Music Box
  {{5,38,48,8,76,64,46,24,40,4.5f,0,56,62}},    // 033 Old Music Box
  {{5,78,38,11,124,36,34,16,40,4.5f,0,72,68}},    // 034 Crystal Music Box
  {{6,70,35,15,100,40,35,25,40,4.5f,0,60,70}},    // 035 Glockenspiel
  {{6,28,25,6,90,85,45,30,40,4.5f,0,50,72}},    // 036 Dark Bars
  {{6,86,28,14,108,34,30,20,40,4.5f,0,66,72}},    // 037 Bright Glockenspiel
  {{7,58,30,12,130,45,50,70,40,4.5f,0,55,72}},    // 038 Tubular Bell
  {{7,44,36,9,150,50,60,72,40,4.5f,0,58,68}},    // 039 Deep Tubular Bell
  {{7,76,26,13,122,40,44,66,40,4.5f,0,62,74}},    // 040 Bright Tubular Bell
 };
} // namespace

void ReviModalAudioProcessor::applyFactoryPreset(int index)
{
 // Every preset sets ALL parameters except Output (SPEC.md
 // section 5), Model included.
 const auto& pr=factoryPresets[juce::jlimit(0,numFactoryPresets-1,index)];
 for(int i=0;i<13;++i) setParameterValue(factoryPresetParameterIDs[i],pr.values[i]);
}

keisoplug::ParameterSnapshot ReviModalAudioProcessor::getFactoryPresetReference(int index) const
{
 keisoplug::ParameterSnapshot s; s.initialised=true;
 const auto& pr=factoryPresets[juce::jlimit(0,numFactoryPresets-1,index)];
 for(int i=0;i<13;++i) s.values[factoryPresetParameterIDs[i]]=pr.values[i];
 return s;
}
bool ReviModalAudioProcessor::getUserPresetReference(const juce::String& name,keisoplug::ParameterSnapshot& outReference) const
{
 // The message-thread cache first (kept fresh on save/delete),
 // the file as a fallback. Editor use only, never audio thread.
 for(const auto& entry:userPresetCache)
   if(entry.first==name){ outReference=entry.second; return true; }
 return keisoplug::loadUserPreset(name,outReference);
}
bool ReviModalAudioProcessor::currentSettingsMatchReference(const keisoplug::ParameterSnapshot& reference) const
{
 if(!reference.initialised) return true;
 for(const auto& [id,value]:reference.values)
 {
   // Output and the preset selector are outside presets, so
   // changing them alone never marks a preset as modified.
   if(id==outputParameterID||id==presetParameterID||isPrototypeParameterID(id)) continue;
   auto* param=apvts.getParameter(id);
   if(param==nullptr) continue;
   // Compare in normalised space: one tolerance covers every
   // parameter range, and 1e-4 is far below the smallest
   // parameter step (0.5 % = 0.005) yet far above float
   // round-trip error through state save/restore.
   if(std::abs(param->getValue()-param->convertTo0to1(value))>1.0e-4f) return false;
 }
 return true;
}

keisoplug::ModalParams ReviModalAudioProcessor::readModalParams() const
{
 keisoplug::ModalParams p;
 p.model=(int)modelParameter->load();
 p.mallet=malletParameter->load();
 p.strike=strikeParameter->load();
 p.noise=noiseParameter->load();
 p.decayPct=decayParameter->load();
 p.damping=dampingParameter->load();
 p.body=bodyParameter->load();
 p.damper=damperParameter->load();
 p.pickup=pickupParameter->load();
 p.tremRate=tremRateParameter->load();
 p.tremDepth=tremDepthParameter->load();
 p.width=widthParameter->load();
 p.velSens=velSensParameter->load();
 p.protoContactLevelDb=protoContactLevelParameter->load();
 p.protoContactAttackMs=protoContactAttackParameter->load();
 p.protoToneLevelDb=protoToneLevelParameter->load();
 p.protoToneAttackMs=protoToneAttackParameter->load();
 return p;
}

void ReviModalAudioProcessor::handleMidiMessage(const juce::MidiMessage& msg,
                                                const keisoplug::ModalParams& params)
{
 if(msg.isNoteOn() && msg.getVelocity()>0)
   dsp.noteOn(msg.getNoteNumber(), msg.getFloatVelocity(), params);
 else if(msg.isNoteOff() || (msg.isNoteOn() && msg.getVelocity()==0))
   dsp.noteOff(msg.getNoteNumber(), params);
 else if(msg.isController())
 {
   const int cc=msg.getControllerNumber();
   const int val=msg.getControllerValue();
   if(cc==64) dsp.setPedal(val>=64, params);            // sustain pedal
   else if(cc==1) dsp.setModWheel(val/127.0f);          // adds to Trem Depth
   else if(cc==120) dsp.panic();                        // all sound off
   else if(cc==123) dsp.allNotesOff(params);            // all notes off
   else if(cc==121)                                     // reset controllers
   { dsp.setPitchBendSemitones(0.0f); dsp.setModWheel(0.0f); dsp.setPedal(false, params); }
 }
 else if(msg.isPitchWheel())
   dsp.setPitchBendSemitones((msg.getPitchWheelValue()-8192)/8192.0f*2.0f);
}

void ReviModalAudioProcessor::prepareToPlay(double sr,int samplesPerBlock)
{
 currentSampleRate=sr;
 dsp.prepare(sr,samplesPerBlock);
 smoothedOutput.reset(sr,0.005);
 smoothedOutput.setCurrentAndTargetValue(juce::Decibels::decibelsToGain(outputParameter->load()));
 lastPreset=-1;
 setLatencySamples(dsp.getLatencySamples());
}
void ReviModalAudioProcessor::releaseResources(){}
bool ReviModalAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{ return layouts.getMainOutputChannelSet()==juce::AudioChannelSet::stereo()
      && layouts.getMainInputChannelSet()==juce::AudioChannelSet::disabled(); }

void ReviModalAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
 juce::ScopedNoDenormals noDenormals;
 buffer.clear();
 if(getTotalNumOutputChannels()<2) return;
 applyPresetIfChanged();
 if(panicRequested.exchange(false)) dsp.panic();
 auto params=readModalParams();
 smoothedOutput.setTargetValue(juce::Decibels::decibelsToGain(outputParameter->load()));
 float* outL=buffer.getWritePointer(0);
 float* outR=buffer.getWritePointer(1);
 const int numSamples=buffer.getNumSamples();
 auto renderSegment=[&](int start,int length)
 {
   if(length<=0) return;
   dsp.render(outL+start,outR+start,length,params);
   for(int n=start;n<start+length;++n)
   { const float g=smoothedOutput.getNextValue(); outL[n]*=g; outR[n]*=g; }
 };
 // Sample-accurate MIDI: render up to each event, then handle it.
 int pos=0;
 for(const auto meta:midi)
 {
   const int eventPos=juce::jlimit(0,numSamples,meta.samplePosition);
   renderSegment(pos,eventPos-pos);
   pos=eventPos;
   const auto msg=meta.getMessage();
   if(msg.isProgramChange())
   {
     const int pc=msg.getProgramChangeNumber();
     if(pc<numFactoryPresets)
     {
       // PC0..39 = factory presets (SPEC.md section 5).
       setParameterValue(presetParameterID,(float)pc);
       lastPreset=pc;
       applyFactoryPreset(pc);
       params=readModalParams();
     }
     else if(pc-numFactoryPresets<(int)userPresetCache.size())
     {
       // PC40+ = user presets, from the message-thread cache.
       applyParameterSnapshot(userPresetCache[(size_t)(pc-numFactoryPresets)].second);
       params=readModalParams();
     }
   }
   else
   {
     // Refresh params per event so knob moves between blocks are
     // honoured by the next struck note.
     params=readModalParams();
     handleMidiMessage(msg,params);
   }
 }
 renderSegment(pos,numSamples-pos);
}
juce::AudioProcessorEditor* ReviModalAudioProcessor::createEditor(){ return new ReviModalAudioProcessorEditor(*this); }
void ReviModalAudioProcessor::getStateInformation(juce::MemoryBlock& dest){ if(auto state=apvts.copyState(); state.isValid()){ juce::ValueTree ab("ABState"); ab.setProperty("activeSlot",activeABSlot,nullptr); ab.setProperty("slotA",keisoplug::snapshotToJSONString(abSlotA),nullptr); ab.setProperty("slotB",keisoplug::snapshotToJSONString(abSlotB),nullptr); state.addChild(ab,-1,nullptr); std::unique_ptr<juce::XmlElement> xml(state.createXml()); copyXmlToBinary(*xml,dest);} }
void ReviModalAudioProcessor::setStateInformation(const void* data,int size){ std::unique_ptr<juce::XmlElement> xml(getXmlFromBinary(data,size)); if(xml!=nullptr&&xml->hasTagName(apvts.state.getType())){ auto tree=juce::ValueTree::fromXml(*xml); auto ab=tree.getChildWithName("ABState"); abSlotA={}; abSlotB={}; activeABSlot=0; if(ab.isValid()){ abSlotA=keisoplug::snapshotFromJSONString(ab.getProperty("slotA","").toString()); abSlotB=keisoplug::snapshotFromJSONString(ab.getProperty("slotB","").toString()); activeABSlot=juce::jlimit(0,1,(int)ab.getProperty("activeSlot",0)); } apvts.replaceState(tree); lastPreset=-1; } }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter(){ return new ReviModalAudioProcessor(); }
