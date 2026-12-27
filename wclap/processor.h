/*
    amsynth's synthesizer as a juce::AudioProcessor. The original has none, its plugins are written by hand for each format. Order,
    names and texts of the parameters are those of its VST2 version, the state is its text, with the tuning files' contents added.

    The synthesizer belongs to the audio thread: parameters and settings are atomics that it takes over at the start of a block, and a
    tuning is a finished TuningMap that is swapped in. The editor's processor (ui.wasm) never plays and has no synthesizer.
*/

#pragma once

#include "core/synth/Synthesizer.h"
#include "core/synth/Parameter.h"
#include "core/synth/TuningMap.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>

/** Holds the original's value, not the normalised one: that keeps what a preset or state says to the last bit. */
class AmsynthParameter final : public juce::AudioProcessorParameter
{
public:
    explicit AmsynthParameter (Param id) : info (id), plain (info.getDefault()) {}

    float getPlain() const noexcept { return plain.load (std::memory_order_relaxed); }
    void setPlain (float value) noexcept;

    float getValue() const override { return normalise (getPlain()); }
    void setValue (float value) override;
    float getDefaultValue() const override { return info.getSteps() == 0 ? normalise (info.getDefault()) : normalise (toRange (info.getDefault())); }
    juce::String getName (int maximumLength) const override { return juce::String (info.getDisplayName()).substring (0, maximumLength); }
    juce::String getLabel() const override { return {}; }
    juce::String getText (float value, int maximumLength) const override;
    float getValueForText (const juce::String& text) const override;
    int getNumSteps() const override { return info.getSteps() > 0 ? info.getSteps() + 1 : juce::AudioProcessor::getDefaultNumParameterSteps(); }
    bool isDiscrete() const override { return info.getSteps() > 0; }
    bool isBoolean() const override { return info.getSteps() == 1; }

private:
    float normalise (float value) const noexcept { return (value - info.getMin()) / (info.getMax() - info.getMin()); }
    float toRange (float value) const noexcept;
    float fromNormalised (float value) const noexcept { return toRange (value * (info.getMax() - info.getMin()) + info.getMin()); }

    mutable Parameter info; // only its description
    std::atomic<float> plain;
};

class AmsynthProcessor final : public juce::AudioProcessor, private Parameter::Observer
{
public:
    AmsynthProcessor();
    ~AmsynthProcessor() override;

    AmsynthParameter& getParameter (int index) const { return *parameters[(size_t) index]; }

    /** The original's properties (Synthesizer::getProperties), for its editor. Main thread. */
    std::map<std::string, std::string> getProperties() const;
    /** From the editor. A tuning file's value is its path. */
    void setProperty (const std::string& name, const std::string& value);

    /** Main thread, while audio runs: what MIDI changed, and a tuning that is no longer used. */
    bool hasMainThreadWork() const noexcept;
    void doMainThreadWork();

    void prepareToPlay (double sampleRate, int) override;
    void releaseResources() override {}
    void reset() override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    const juce::String getName() const override { return "amsynth"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 30.0; } // the longest release is 15.6 s, the longest reverb about 12 s
    bool isBusesLayoutSupported (const BusesLayout& layout) const override { return layout.getMainOutputChannelSet() == juce::AudioChannelSet::stereo(); }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void* data, int size) override;

    bool hasEditor() const override;
    juce::AudioProcessorEditor* createEditor() override;

private:
    struct TuningFile
    {
        std::string name, contents; // without contents: a path from a state of the original
        bool operator== (const TuningFile& other) const { return name == other.name && contents == other.contents; }
    };

    static std::unique_ptr<TuningMap> makeTuning (const TuningFile& scale, const TuningFile& keyMap);
    void setTuning (TuningFile scale, TuningFile keyMap);
    bool applyProperty (const std::string& name, const std::string& value);

    // audio thread
    void takeOverSettings();
    void handleMidi (const juce::uint8* data, int size);
    void parameterDidChange (const Parameter&) override;

    std::array<AmsynthParameter*, kAmsynthParameterCount> parameters {};

    // main thread
    std::string presetName, bankName { "User bank" };
    int presetNumber = 0;
    TuningFile tuningScale, tuningKeyMap;

    // both
    std::atomic<int> maxPolyphony { 0 }, midiChannel { 0 }, pitchBendRange { 2 };
    std::atomic<TuningMap*> nextTuning { nullptr }, usedTuning { nullptr };
    std::atomic<bool> pitchBendRangeMoved { false };

    // audio thread
    std::unique_ptr<Synthesizer> synth;
    std::array<float, kAmsynthParameterCount> applied {};
    int appliedPitchBendRange = 0;
    bool applying = false;
};
