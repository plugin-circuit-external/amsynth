// In place of src/core/filesystem.cpp: the editor's files are in memory, and the engine opens none.

#include "core/filesystem.h"

#if AMSYNTH_EDITOR
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <dirent.h>
#endif

filesystem& filesystem::get()
{
    static filesystem singleton;
    return singleton;
}

filesystem::filesystem()
{
#if AMSYNTH_EDITOR
    factory_banks = "/amsynth/banks";
    skins = "/amsynth/skins";
    config = "/amsynth/user/config";
    user_banks = "/amsynth/user/banks";
    default_bank = user_banks + "/default";
    mkdir ("/amsynth/user", 0755);
    mkdir (user_banks.c_str(), 0755);

    // As the original does when it starts for the first time
    std::ofstream (default_bank, std::ios::binary) << std::ifstream (factory_banks + "/amsynth_factory.bank", std::ios::binary).rdbuf();

    // The editor asks the file system which banks can be changed
    if (auto* directory = opendir (factory_banks.c_str()))
    {
        while (const auto* entry = readdir (directory))
            if (entry->d_name[0] != '.')
                chmod ((factory_banks + "/" + entry->d_name).c_str(), 0444);
        closedir (directory);
    }
#endif
}
