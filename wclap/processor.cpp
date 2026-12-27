#include "processor.h"

#include "core/synth/MidiController.h"
#include "core/synth/Preset.h"
#include "core/synth/PresetController.h"
#include "core/synth/VoiceAllocationUnit.h"
#include "core/synth/VoiceBoard.h"
#include "freeverb/revmodel.hpp"

#include "FirstPreset.h"

#include <limits>
#include <sstream>

//==============================================================================
float AmsynthParameter::toRange (float value) const noexcept // as Parameter::setValue
{
    value = std::min (std::max (value, info.getMin()), info.getMax());
    if (info.getStep() > 0.0f)
        value = info.getMin() + roundf ((value - info.getMin()) / info.getStep()) * info.getStep();
    return value;
}

void AmsynthParameter::setPlain (float value) noexcept
{
    if (std::isfinite (value))
        plain.store (toRange (value), std::memory_order_relaxed);
}

void AmsynthParameter::setValue (float value)
{
    // A host or the editor may hand back what it was told: that must not change the last bits
    if (std::isfinite (value) && ! juce::exactlyEqual (value, getValue()))
        plain.store (fromNormalised (value), std::memory_order_relaxed);
}

juce::String AmsynthParameter::getText (float value, int maximumLength) const
{
    char text[64] {};
    const auto plainValue = fromNormalised (std::isfinite (value) ? value : 0.0f);
    if (parameter_get_display (info.getId(), plainValue, text, sizeof (text)) > 0)
        return juce::String::fromUTF8 (text).substring (0, maximumLength);
    return juce::String (plainValue, 2).substring (0, maximumLength); // the original shows nothing
}

float AmsynthParameter::getValueForText (const juce::String& text) const
{
    const auto wanted = text.trim();
    if (const auto steps = info.getSteps(); steps > 0)
        for (int i = 0; i <= steps; ++i)
            if (const auto value = (float) i / (float) steps; getText (value, 64).equalsIgnoreCase (wanted))
                return value;

    float value = 0;
    if (! info.valueFromText (wanted.toRawUTF8(), &value))
        value = wanted.getFloatValue();
    return std::isfinite (value) ? normalise (toRange (value)) : getValue();
}

//==============================================================================
AmsynthProcessor::AmsynthProcessor() : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    for (int i = 0; i < kAmsynthParameterCount; ++i)
        addParameter (parameters[(size_t) i] = new AmsynthParameter ((Param) i));

    // The original starts with the first preset of the user's bank, which is a copy of the factory bank
    setStateInformation (firstPreset, (int) sizeof (firstPreset) - 1);
}

AmsynthProcessor::~AmsynthProcessor()
{
    delete nextTuning.exchange (nullptr);
    delete usedTuning.exchange (nullptr);
}

//==============================================================================
std::map<std::string, std::string> AmsynthProcessor::getProperties() const
{
    std::map<std::string, std::string> properties {
        { PROP_NAME (max_polyphony), std::to_string (maxPolyphony.load()) },
        { PROP_NAME (midi_channel), std::to_string (midiChannel.load()) },
        { PROP_NAME (pitch_bend_range), std::to_string (pitchBendRange.load()) },
        { PROP_NAME (preset_bank_name), bankName },
        { PROP_NAME (preset_name), presetName },
        { PROP_NAME (preset_number), std::to_string (presetNumber) }
    };
    if (! tuningKeyMap.name.empty())
        properties[PROP_NAME (tuning_kbm_file)] = tuningKeyMap.name;
    if (! tuningScale.name.empty())
        properties[PROP_NAME (tuning_scl_file)] = tuningScale.name;
    return properties;
}

/** std::stoi throws, and a state may say anything. */
static int toInt (const std::string& text, int fallback, int max)
{
    std::istringstream stream (text);
    int value = 0;
    return stream >> value && value >= 0 && value <= max ? value : fallback;
}

/** Everything but the tuning. Returns whether something changed. */
bool AmsynthProcessor::applyProperty (const std::string& name, const std::string& value)
{
    const auto set = [] (auto& target, auto newValue)
    {
        const auto changed = target != newValue;
        target = newValue;
        return changed;
    };
    const auto setAtomic = [] (std::atomic<int>& target, int newValue) { return target.exchange (newValue) != newValue; };

    if (name == PROP_NAME (max_polyphony))    return setAtomic (maxPolyphony, toInt (value, 0, 128));
    if (name == PROP_NAME (midi_channel))     return setAtomic (midiChannel, toInt (value, 0, 16));
    if (name == PROP_NAME (pitch_bend_range)) return setAtomic (pitchBendRange, toInt (value, 2, 127));
    if (name == PROP_NAME (preset_number))    return set (presetNumber, toInt (value, 0, PresetController::kNumPresets - 1));
    if (name == PROP_NAME (preset_bank_name)) return set (bankName, value);
    if (name == PROP_NAME (preset_name))      return set (presetName, value);
    return false;
}

void AmsynthProcessor::setProperty (const std::string& name, const std::string& value)
{
    const auto isScale = name == PROP_NAME (tuning_scl_file);
    auto changed = false;

    if (isScale || name == PROP_NAME (tuning_kbm_file))
    {
        TuningFile file;
        if (! value.empty())
        {
            const juce::File path (juce::String::fromUTF8 (value.c_str()));
            if (path.getSize() > 1 << 20)
                return;
            file = { path.getFileName().toStdString(), path.loadFileAsString().toStdString() };
            if (file.contents.empty() || makeTuning (isScale ? file : TuningFile {}, isScale ? TuningFile {} : file) == nullptr)
                return; // as the original: a file that can't be read changes nothing
        }
        changed = ! (file == (isScale ? tuningScale : tuningKeyMap));
        setTuning (isScale ? file : tuningScale, isScale ? tuningKeyMap : file);
    }
    else
    {
        changed = applyProperty (name, value);
    }

    if (changed)
        updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
}

//==============================================================================
std::unique_ptr<TuningMap> AmsynthProcessor::makeTuning (const TuningFile& scale, const TuningFile& keyMap)
{
    auto tuning = std::make_unique<TuningMap>();
    if (! scale.contents.empty())
        if (std::istringstream stream (scale.contents); tuning->loadScale (stream, scale.name) != 0)
            return nullptr;
    if (! keyMap.contents.empty())
        if (std::istringstream stream (keyMap.contents); tuning->loadKeyMap (stream, keyMap.name) != 0)
            return nullptr;
    for (int note = 0; note < 128; ++note)
        if (const auto pitch = tuning->noteToPitch (note); ! (std::abs (pitch) < 1.0e30))
            return nullptr;
    return tuning;
}

void AmsynthProcessor::setTuning (TuningFile scale, TuningFile keyMap)
{
    if (scale == tuningScale && keyMap == tuningKeyMap)
        return; // the swap ends all notes

    tuningScale = std::move (scale);
    tuningKeyMap = std::move (keyMap);

    auto tuning = makeTuning (tuningScale, tuningKeyMap);
    delete nextTuning.exchange ((tuning != nullptr ? std::move (tuning) : std::make_unique<TuningMap>()).release());
}

bool AmsynthProcessor::hasMainThreadWork() const noexcept
{
    return usedTuning.load() != nullptr || pitchBendRangeMoved.load();
}

void AmsynthProcessor::doMainThreadWork()
{
    delete usedTuning.exchange (nullptr);
    if (pitchBendRangeMoved.exchange (false))
        updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
}

//==============================================================================
void AmsynthProcessor::getStateInformation (juce::MemoryBlock& block)
{
    Preset preset (presetName);
    for (int i = 0; i < kAmsynthParameterCount; ++i)
        preset.getParameter (i).setValue (getParameter (i).getPlain());

    auto properties = getProperties();
    const auto encode = [] (const std::string& text) { return juce::Base64::toBase64 (text.data(), text.size()).toStdString(); };
    if (! tuningKeyMap.contents.empty())
        properties["tuning_kbm_data"] = encode (tuningKeyMap.contents);
    if (! tuningScale.contents.empty())
        properties["tuning_scl_data"] = encode (tuningScale.contents);

    std::stringstream stream;
    preset.toString (stream);
    for (const auto& [name, value] : properties)
        stream << "<property> " << name << " " << value << "\n";

    const auto text = stream.str();
    block.replaceAll (text.data(), text.size());
}

void AmsynthProcessor::setStateInformation (const void* data, int size)
{
    if (data == nullptr || size <= 0)
        return;

    const std::string text (static_cast<const char*> (data), (size_t) size);
    Preset preset;
    if (! preset.fromString (text))
        return;

    // What the state doesn't mention goes back to its default, a tuning above all
    std::map<std::string, std::string> properties {
        { PROP_NAME (max_polyphony), "" }, { PROP_NAME (midi_channel), "" }, { PROP_NAME (pitch_bend_range), "" },
        { PROP_NAME (preset_bank_name), bankName }, { PROP_NAME (preset_number), std::to_string (presetNumber) }
    };
    std::istringstream input (text);
    for (std::string line; std::getline (input, line);)
    {
        std::istringstream stream (line);
        std::string type, name, value;
        if (! (stream >> type >> name) || type != "<property>")
            continue;
        stream.get();
        std::getline (stream, value); // may contain spaces
        properties[name] = value;
    }

    for (int i = 0; i < kAmsynthParameterCount; ++i)
        getParameter (i).setPlain (preset.getParameter (i).getValue());

    properties[PROP_NAME (preset_name)] = preset.getName();
    for (const auto& [name, value] : properties)
        applyProperty (name, value);

    const auto decode = [] (const std::string& encoded)
    {
        juce::MemoryOutputStream decoded;
        if (! juce::Base64::convertFromBase64 (decoded, encoded))
            return std::string();
        return std::string (static_cast<const char*> (decoded.getData()), decoded.getDataSize());
    };
    TuningFile scale { properties[PROP_NAME (tuning_scl_file)], decode (properties["tuning_scl_data"]) };
    TuningFile keyMap { properties[PROP_NAME (tuning_kbm_file)], decode (properties["tuning_kbm_data"]) };
    setTuning (std::move (scale), std::move (keyMap));
}

//==============================================================================
void AmsynthProcessor::prepareToPlay (double sampleRate, int)
{
    if (synth == nullptr)
    {
        synth = std::make_unique<Synthesizer>();
        synth->getPresetController()->getCurrentPreset().addObserver (this, false);
        applied.fill (std::numeric_limits<float>::quiet_NaN());
        appliedPitchBendRange = -1;
    }

    synth->setSampleRate ((int) sampleRate);
    reset();
}

void AmsynthProcessor::reset()
{
    if (synth == nullptr)
        return;

    takeOverSettings();
    synth->_voiceAllocationUnit->HandleMidiAllSoundOff();
}

void AmsynthProcessor::takeOverSettings()
{
    auto& voices = *synth->_voiceAllocationUnit;
    const juce::ScopedValueSetter<bool> scope (applying, true);

    auto& preset = synth->getPresetController()->getCurrentPreset();
    for (int i = 0; i < kAmsynthParameterCount; ++i)
        if (const auto value = getParameter (i).getPlain(); ! juce::exactlyEqual (value, applied[(size_t) i]))
        {
            applied[(size_t) i] = value;
            preset.getParameter (i).setValue (value);
        }

    voices.SetMaxVoices (maxPolyphony.load (std::memory_order_relaxed));
    if (const auto range = pitchBendRange.load (std::memory_order_relaxed); range != appliedPitchBendRange)
        synth->setPitchBendRangeSemitones (appliedPitchBendRange = range);
    if (const auto channel = midiChannel.load (std::memory_order_relaxed); channel != synth->getMidiChannel())
    {
        synth->_midiController->assignedChannel = (unsigned char) channel;
        voices.resetAllVoices(); // the ends of held notes may come on another channel
    }

    // The main thread deletes the last one first
    if (nextTuning.load (std::memory_order_relaxed) != nullptr && usedTuning.load (std::memory_order_relaxed) == nullptr)
    {
        if (auto* tuning = nextTuning.exchange (nullptr))
        {
            std::swap (voices.tuningMap, *tuning);
            usedTuning.store (tuning);
            voices.resetAllVoices(); // a held key may not exist any more
        }
    }
}

void AmsynthProcessor::parameterDidChange (const Parameter& parameter)
{
    if (applying)
        return;

    // A MIDI controller moved it
    const auto index = (size_t) parameter.getId();
    applied[index] = parameter.getValue();
    parameters[index]->setPlain (parameter.getValue());
    parameters[index]->sendValueChangedMessageToListeners (parameters[index]->getValue());
}

void AmsynthProcessor::handleMidi (const juce::uint8* data, int size)
{
    // MidiController reads the data of system messages as if they belonged to the message before
    if (size < 2 || data[0] < 0x80 || data[0] >= 0xf0)
        return;
    // Programs and banks are files, which only the editor has
    const auto status = data[0] & 0xf0;
    if (status == 0xc0 || (status == 0xb0 && data[1] == 0))
        return;

    synth->getMidiController()->HandleMidiData (data, (unsigned) size);

    if (const auto range = synth->getPitchBendRangeSemitones(); range != appliedPitchBendRange)
    {
        appliedPitchBendRange = range;
        pitchBendRange.store (range);
        pitchBendRangeMoved.store (true);
    }
}

void AmsynthProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    if (synth == nullptr)
    {
        buffer.clear();
        return;
    }

    takeOverSettings();

    // As Synthesizer::process, without its lists
    auto* left = buffer.getWritePointer (0);
    auto* right = buffer.getWritePointer (1);
    const auto numSamples = buffer.getNumSamples();
    int position = 0;

    const auto render = [&] (int end)
    {
        while (position < end)
        {
            const auto size = std::min (end - position, (int) VoiceBoard::kMaxProcessBufferSize);
            synth->_voiceAllocationUnit->Process (left + position, right + position, (unsigned) size);
            position += size;
        }
    };

    for (const auto message : midi)
    {
        render (std::min (message.samplePosition, numSamples));
        handleMidi (message.data, message.numBytes);
    }
    render (numSamples);
    midi.clear();
}
