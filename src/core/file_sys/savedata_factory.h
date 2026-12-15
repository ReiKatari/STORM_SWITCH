// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>
#include "common/common_funcs.h"
#include "common/common_types.h"
#include "core/file_sys/fs_save_data_types.h"
#include "core/file_sys/vfs/vfs.h"
#include "core/hle/result.h"

namespace Core {
class System;
}

namespace FileSys {

constexpr const char* GetSaveDataSizeFileName() {
    return ".yuzu_save_size";
}

constexpr const char* GetSaveDataExtraDataFileName() {
    return ".storm_save_extra.bin";
}

using ProgramId = u64;

/// File system interface to the SaveData archive
class SaveDataFactory {
public:
    struct SaveDataEntry {
        SaveDataSpaceId space{};
        SaveDataAttribute attribute{};
        u64 save_data_id{};
        u64 save_image_size{};
        VirtualDir dir{};
    };

    explicit SaveDataFactory(Core::System& system_, ProgramId program_id_,
                             VirtualDir save_directory_);
    ~SaveDataFactory();

    VirtualDir Create(SaveDataSpaceId space, const SaveDataAttribute& meta) const;
    VirtualDir Open(SaveDataSpaceId space, const SaveDataAttribute& meta) const;

    VirtualDir GetSaveDataSpaceDirectory(SaveDataSpaceId space) const;

    static std::string GetSaveDataSpaceIdPath(SaveDataSpaceId space);
    static std::string GetSpaceRelativePath(ProgramId program_id, const VirtualDir& space_dir,
                                            SaveDataSpaceId space, SaveDataType type, u64 title_id,
                                            u128 user_id, u64 save_id);
    static std::string GetFullPath(ProgramId program_id, VirtualDir dir, SaveDataSpaceId space,
                                   SaveDataType type, u64 title_id, u128 user_id, u64 save_id);
    static std::string GetUserGameSaveDataRoot(u128 user_id, bool future);

    static std::optional<SaveDataExtraData> ReadExtraDataFromDir(const VirtualDir& save_dir);
    static bool WriteExtraDataToDir(const VirtualDir& save_dir, const SaveDataExtraData& extra);
    static SaveDataExtraData MakeDefaultExtraData(const VirtualDir& save_dir,
                                                  const SaveDataAttribute& attr, u64 owner_id = 0,
                                                  s64 available_size = 0, s64 journal_size = 0,
                                                  u32 flags = 0);
    static u64 ComputeSaveDataId(SaveDataSpaceId space, const SaveDataAttribute& attr);
    static std::vector<SaveDataEntry> EnumerateSaveData(SaveDataSpaceId space,
                                                        const VirtualDir& space_dir);

    SaveDataSize ReadSaveDataSize(SaveDataType type, u64 title_id, u128 user_id) const;
    void WriteSaveDataSize(SaveDataType type, u64 title_id, u128 user_id,
                           SaveDataSize new_value) const;

    void SetAutoCreate(bool state);

private:
    Core::System& system;
    ProgramId program_id;
    VirtualDir dir;
    bool auto_create{true};
};

} // namespace FileSys
