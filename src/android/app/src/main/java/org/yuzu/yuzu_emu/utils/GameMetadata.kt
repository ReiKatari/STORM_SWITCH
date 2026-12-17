// SPDX-FileCopyrightText: Copyright 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

package org.yuzu.yuzu_emu.utils

object GameMetadata {
    external fun getIsValid(path: String): Boolean

    external fun isBaseGame(path: String): Boolean

    external fun getBuildId(path: String): String

    external fun getTitle(path: String): String

    external fun getProgramId(path: String): String

    external fun getDeveloper(path: String): String

    external fun getVersion(path: String, reload: Boolean): String

    external fun getInternalVersion(path: String): String

    external fun getAddonCount(path: String): Int

    external fun getModCount(path: String): Int

    external fun getIcon(path: String): ByteArray

    external fun getIsHomebrew(path: String): Boolean

    external fun getPlatformFlags(path: String): Int

    external fun resetMetadata()
}
