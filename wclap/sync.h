/*
    What the editor (ui.wasm) and the engine (module.wasm) exchange beside parameters and whole states:

        file      both           a file of the user's folder (banks and settings), see wclap_juce/file_sync.h
        filesDone module -> UI   all of the user's files were sent
*/

#pragma once

#include <wclap_juce/file_sync.h>
#include <wclap_juce/protocol.h>

namespace amsynth_sync
{
enum Frame : uint8_t
{
    kFile = juce::webclap::protocol::firstPluginType,
    kFilesDone
};
} // namespace amsynth_sync
