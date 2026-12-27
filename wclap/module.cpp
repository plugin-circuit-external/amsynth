// amsynth as module.wasm, wrapped by circuit-forge's plugin.cpp. The page's files are kept here, see sync.h.

#include <wclap_juce/plugin.h>

#include <clap/plugin-features.h>

#include "processor.h"
#include "sync.h"

namespace
{
struct SynthPage final : wclap_juce::PageExtension
{
    void opened() override
    {
        files.forget();
        sending = true;
    }

    void receive (juce::AudioProcessor&, uint8_t type, const void* payload, size_t size) override
    {
        if (type == amsynth_sync::kFile)
            files.receive (payload, size);
    }

    void update (juce::AudioProcessor&, const Sender& send) override
    {
        if (sending && files.sendChanges ([&] (const std::vector<uint8_t>& payload) { send (amsynth_sync::kFile, payload.data(), payload.size()); }, 1 << 20))
        {
            sending = false;
            send (amsynth_sync::kFilesDone, nullptr, 0);
        }
    }

    void runMainThread (juce::AudioProcessor& processor) override { static_cast<AmsynthProcessor&> (processor).doMainThreadWork(); }
    bool needsMainThread (juce::AudioProcessor& processor) const noexcept override { return static_cast<AmsynthProcessor&> (processor).hasMainThreadWork(); }

private:
    bool sending = false;
    wclap_juce::FileSync files { juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("amsynth") };
};
} // namespace

std::unique_ptr<wclap_juce::PageExtension> wclap_juce::createPageExtension() { return std::make_unique<SynthPage>(); }

bool AmsynthProcessor::hasEditor() const { return false; }
juce::AudioProcessorEditor* AmsynthProcessor::createEditor() { return nullptr; }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new AmsynthProcessor(); }

const wclap_juce::PluginInfo& wclap_juce::getPluginInfo()
{
    static const char* const features[] = { CLAP_PLUGIN_FEATURE_INSTRUMENT, CLAP_PLUGIN_FEATURE_SYNTHESIZER, CLAP_PLUGIN_FEATURE_STEREO, nullptr };

    static const PluginInfo info {
        "com.github.amsynth.amsynth",
        "amsynth",
        "Nick Dowell",
        "https://amsynth.github.io/",
        JucePlugin_VersionString,
        "Virtual analog synthesizer with two oscillators, a filter, distortion and reverb",
        features,
        "/ui/index.html",
        600,
        425
    };

    return info;
}
