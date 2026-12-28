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
 addPct(noiseParameterID,"Noise",25.0f);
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
 // Factory preset selector. The editor reads these names back from
 // this parameter, so this list is the single source of truth.
 layout.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{presetParameterID,1},"Preset",juce::StringArray{
   "001: Tine Piano","002: Soft Tine","003: Bark Tine","004: Tremolo Tine",
   "005: Reed Piano","006: Warm Reed","007: Marimba","008: Soft Marimba",
   "009: Vibraphone","010: Kalimba","011: Music Box","012: Glockenspiel",
   "013: Tubular Bell","014: Dark Bars"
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
 { if(rp->paramID==presetParameterID||rp->paramID==outputParameterID) continue; s.values[rp->paramID]=rp->convertFrom0to1(rp->getValue()); }
 return s;
}
void ReviModalAudioProcessor::applyParameterSnapshot(const keisoplug::ParameterSnapshot& s)
{
 if(!s.initialised) return;
 for(auto* p:getParameters()) if(auto* rp=dynamic_cast<juce::RangedAudioParameter*>(p))
 { if(rp->paramID==outputParameterID) continue; auto it=s.values.find(rp->paramID); if(it!=s.values.end()) rp->setValueNotifyingHost(rp->convertTo0to1(it->second)); }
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
void ReviModalAudioProcessor::applyFactoryPreset(int index)
{
 // Every preset sets ALL parameters except Output (SPEC.md
 // section 5), Model included.
 struct P{float model,mallet,strike,noise,decay,damping,body,damper,pickup,tremRate,tremDepth,width,velSens;};
 static const P presets[numFactoryPresets]={
  {0,50,30,25,100,50,50,60,40,4.5f,0,50,70},    // 001 Tine Piano
  {0,25,35,18,110,55,55,60,20,4.5f,0,45,75},    // 002 Soft Tine
  {0,78,25,35,95,42,45,65,85,4.5f,0,55,80},     // 003 Bark Tine
  {0,52,30,22,115,50,52,60,45,3.8f,55,70,70},   // 004 Tremolo Tine
  {1,55,30,28,100,48,45,62,50,4.5f,0,50,72},    // 005 Reed Piano
  {1,32,38,18,110,60,58,60,28,3.5f,25,55,75},   // 006 Warm Reed
  {2,48,28,22,100,50,55,45,40,4.5f,0,55,72},    // 007 Marimba
  {2,22,35,14,80,58,60,45,40,4.5f,0,50,78},     // 008 Soft Marimba
  {3,45,30,16,120,45,58,70,40,4.2f,45,55,70},   // 009 Vibraphone
  {4,55,40,35,100,50,45,65,40,4.5f,0,60,75},    // 010 Kalimba
  {5,60,45,20,115,42,40,20,40,4.5f,0,65,65},    // 011 Music Box
  {6,70,35,30,100,40,35,25,40,4.5f,0,60,70},    // 012 Glockenspiel
  {7,58,30,24,130,45,50,70,40,4.5f,0,55,72},    // 013 Tubular Bell
  {6,28,25,12,90,85,45,30,40,4.5f,0,50,72},     // 014 Dark Bars
 };
 const auto& pr=presets[juce::jlimit(0,numFactoryPresets-1,index)];
 setParameterValue(modelParameterID,pr.model);
 setParameterValue(malletParameterID,pr.mallet);
 setParameterValue(strikeParameterID,pr.strike);
 setParameterValue(noiseParameterID,pr.noise);
 setParameterValue(decayParameterID,pr.decay);
 setParameterValue(dampingParameterID,pr.damping);
 setParameterValue(bodyParameterID,pr.body);
 setParameterValue(damperParameterID,pr.damper);
 setParameterValue(pickupParameterID,pr.pickup);
 setParameterValue(tremRateParameterID,pr.tremRate);
 setParameterValue(tremDepthParameterID,pr.tremDepth);
 setParameterValue(widthParameterID,pr.width);
 setParameterValue(velSensParameterID,pr.velSens);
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
       // PC0..13 = factory presets (SPEC.md section 5).
       setParameterValue(presetParameterID,(float)pc);
       lastPreset=pc;
       applyFactoryPreset(pc);
       params=readModalParams();
     }
     else if(pc-numFactoryPresets<(int)userPresetCache.size())
     {
       // PC14+ = user presets, from the message-thread cache.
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
