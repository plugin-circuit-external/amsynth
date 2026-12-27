/*
    amsynth's editor as ui.wasm.

    The original's MainComponent works on a PresetController and its current preset. AmsynthEditor connects those with a stand-in
    AmsynthProcessor that never plays, whose parameters and state the kit's bridge carries. The user's banks go through sync.h.

    The exports at the end are called from webclap-ui.js.
*/

#include <emscripten.h>

#include <wclap_juce/editor.h>
#include <wclap_juce/editor_bridge.h>

#include "WebFonts.h"
#include "core/Configuration.h"
#include "core/filesystem.h"
#include "core/gui/MainComponent.h"
#include "core/synth/PresetController.h"
#include "processor.h"
#include "sync.h"

#include <ctime>

EM_JS (void, wclap_js_send, (const void* data, int size), {
    const host = Module["webclapHost"];
    if (host && host.send) host.send (HEAPU8.slice (data, data + size));
});

namespace
{
void sendToHost (const void* data, size_t size) { wclap_js_send (data, (int) size); }

class AmsynthEditor final : public juce::AudioProcessorEditor, private Parameter::Observer
{
public:
    explicit AmsynthEditor (AmsynthProcessor& p) : AudioProcessorEditor (p), synth (p)
    {
        updateParameters();
        presets.getCurrentPreset().addObserver (this, false);
        main.sendProperty = [this] (const char* name, const char* value) { synth.setProperty (name, value); };
        showProperties();
        addAndMakeVisible (main);
        setSize (main.getWidth(), main.getHeight());
    }

    /** After a state from the host: the values are parameters, but not the bank, name and settings. */
    void showProperties()
    {
        for (const auto& [name, value] : synth.getProperties())
            main.propertyChanged (name.c_str(), value.c_str());
    }

    /** Once per frame. */
    void update()
    {
        updateParameters();
        // Paste brings a name along and doesn't tell
        synth.setProperty (PROP_NAME (preset_name), presets.getCurrentPreset().getName());
    }

private:
    void updateParameters()
    {
        const juce::ScopedValueSetter<bool> scope (updating, true);
        for (int i = 0; i < kAmsynthParameterCount; ++i)
            presets.getCurrentPreset().getParameter (i).setValue (synth.getParameter (i).getPlain());
    }

    void parameterDidChange (const Parameter& changed) override
    {
        if (updating)
            return;
        auto& parameter = synth.getParameter (changed.getId());
        parameter.setPlain (changed.getValue());
        parameter.sendValueChangedMessageToListeners (parameter.getValue());
    }

    void parameterBeginEdit (const Parameter& edited) override { synth.getParameter (edited.getId()).beginChangeGesture(); }
    void parameterEndEdit (const Parameter& edited) override { synth.getParameter (edited.getId()).endChangeGesture(); }

    AmsynthProcessor& synth;
    PresetController presets;
    MainComponent main { &presets };
    bool updating = false;
};

struct App
{
    App()
    {
        srand ((unsigned) time (nullptr)); // for "Randomise"
        files.setShipped();
        bridge.onPluginFrame = [this] (juce::uint8 type, const juce::uint8* payload, size_t size) { receiveFrame (type, payload, size); };
        bridge.onRemoteState = [this] { stateArrived = true; };
        bridge.sendHello();
    }

    void createEditor()
    {
        if (editor != nullptr)
            processor.editorBeingDeleted (editor.get());
        editor.reset();
        editor.reset (static_cast<AmsynthEditor*> (processor.createEditorIfNeeded()));
        editor->setTopLeftPosition (0, 0);
        juce::webclap::setDesktop (editor->getWidth(), editor->getHeight(), pixelRatio);

        editor->addToDesktop (0);
        editor->setVisible (true);
        bridge.sendResize (editor->getWidth(), editor->getHeight());
    }

    void tick (double timeMs)
    {
        if (startTime < 0)
            startTime = timeMs;

        // The banks are read when the editor is made. Without an answer from the module after a second, it shows the defaults
        if (editor == nullptr && (hasUserFiles || (bridge.getSnapshotsReceived() == 0 && timeMs - startTime > 1000.0)))
            createEditor();

        if (editor != nullptr)
        {
            if (std::exchange (stateArrived, false))
                editor->showProperties();
            editor->update();
        }

        bridge.flush();

        if (hasUserFiles && timeMs - lastFiles > 100.0)
        {
            lastFiles = timeMs;
            files.sendChanges ([this] (const std::vector<uint8_t>& payload) { bridge.sendPluginFrame (amsynth_sync::kFile, payload.data(), payload.size()); }, 4 << 20);
        }
    }

    juce::ScopedJuceInitialiser_GUI juce;
    AmsynthProcessor processor;
    juce::webclap::ProcessorBridge bridge { processor, sendToHost };
    std::unique_ptr<AmsynthEditor> editor;
    double pixelRatio = 1.0;

private:
    void receiveFrame (juce::uint8 type, const juce::uint8* payload, size_t size)
    {
        if (type == amsynth_sync::kFile)
        {
            files.receive (payload, size);
        }
        else if (type == amsynth_sync::kFilesDone)
        {
            hasUserFiles = true;
            Preset::setLockedParameterNames (Configuration::get().locked_parameters);
            if (editor != nullptr) // made without the module
            {
                PresetController::rescanPresetBanks();
                createEditor();
            }
        }
    }

    wclap_juce::FileSync files { juce::File (filesystem::get().user_banks).getParentDirectory() };
    double startTime = -1.0, lastFiles = 0.0;
    bool hasUserFiles = false, stateArrived = false;
};

App* app = nullptr;
} // namespace

bool AmsynthProcessor::hasEditor() const { return true; }
juce::AudioProcessorEditor* AmsynthProcessor::createEditor() { return new AmsynthEditor (*this); }

extern "C"
{
EMSCRIPTEN_KEEPALIVE void wclap_ui_set_screen (int width, int height)
{
    juce::webclap::setScreenSize (width, height);
}

EMSCRIPTEN_KEEPALIVE int wclap_ui_init (double pixelRatio)
{
    if (app != nullptr)
        return 1;

    juce::webclap::registerFont (WebFonts::DejaVuSans_ttf, (size_t) WebFonts::DejaVuSans_ttfSize, true);
    juce::webclap::setDesktop (16, 16, pixelRatio);
    app = new App();
    app->pixelRatio = pixelRatio;
    return 1;
}

/** Returns the number of dirty rectangles to copy to the canvas. */
EMSCRIPTEN_KEEPALIVE int wclap_ui_frame (double timeMs)
{
    if (app == nullptr)
        return 0;

    const auto changed = juce::webclap::tick (timeMs);
    app->tick (timeMs);

    return changed ? (int) juce::webclap::getDirtyRects().size() : 0;
}

EMSCRIPTEN_KEEPALIVE void wclap_ui_set_desktop (int width, int height, double pixelRatio)
{
    if (app != nullptr)
        app->pixelRatio = pixelRatio;

    juce::webclap::setDesktop (width, height, pixelRatio);
}

EMSCRIPTEN_KEEPALIVE const uint8_t* wclap_ui_framebuffer() { return juce::webclap::getFramebuffer(); }
EMSCRIPTEN_KEEPALIVE int wclap_ui_framebuffer_width()      { return juce::webclap::getFramebufferWidth(); }
EMSCRIPTEN_KEEPALIVE int wclap_ui_framebuffer_height()     { return juce::webclap::getFramebufferHeight(); }

/** x, y, width, height per rectangle, physical pixels. */
EMSCRIPTEN_KEEPALIVE const int* wclap_ui_dirty_rects()
{
    return reinterpret_cast<const int*> (juce::webclap::getDirtyRects().data());
}

EMSCRIPTEN_KEEPALIVE void wclap_ui_mouse (int type, float x, float y, int buttons, int modifiers)
{
    juce::webclap::mouse ((juce::webclap::MouseEventType) type, x, y, buttons, modifiers);
}

EMSCRIPTEN_KEEPALIVE int wclap_ui_wheel (float x, float y, float deltaX, float deltaY, int isSmooth, int modifiers)
{
    return juce::webclap::wheel (x, y, deltaX, deltaY, isSmooth != 0, modifiers) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE int wclap_ui_key (int isDown, int keyCode, int textCharacter, int modifiers)
{
    return juce::webclap::key (isDown != 0, keyCode, (juce::juce_wchar) textCharacter, modifiers) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE void wclap_ui_focus (int hasFocus) { juce::webclap::focus (hasFocus != 0); }

EMSCRIPTEN_KEEPALIVE void wclap_ui_clipboard (const char* utf8)
{
    juce::webclap::setClipboardText (juce::String::fromUTF8 (utf8));
}

/** A protocol frame from the DSP side (relayed by the host). */
EMSCRIPTEN_KEEPALIVE void wclap_ui_receive (const uint8_t* data, int size)
{
    if (app != nullptr)
        app->bridge.receive (data, (size_t) size);
}

/** Parameter list as JSON, for test hosts that have no DSP module to ask. Not part of the protocol. */
EMSCRIPTEN_KEEPALIVE const char* wclap_ui_describe()
{
    static std::string json;

    if (app == nullptr)
        return "[]";

    juce::Array<juce::var> list;

    for (auto* parameter : app->processor.getParameters())
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("id", (juce::int64) juce::webclap::ProcessorBridge::clapIdFor (*parameter));
        object->setProperty ("name", parameter->getName (64));
        object->setProperty ("value", parameter->getValue());
        object->setProperty ("text", parameter->getCurrentValueAsText());
        list.add (juce::var (object));
    }

    json = juce::JSON::toString (juce::var (list), true).toStdString();
    return json.c_str();
}

/** Display text for a normalised value, for the same test hosts. */
EMSCRIPTEN_KEEPALIVE const char* wclap_ui_value_text (uint32_t clapId, double value)
{
    static std::string text;

    if (app == nullptr)
        return "";

    if (auto* parameter = app->bridge.findParameter (clapId))
        text = parameter->getText ((float) value, 32).toStdString();
    else
        text.clear();

    return text.c_str();
}
}
