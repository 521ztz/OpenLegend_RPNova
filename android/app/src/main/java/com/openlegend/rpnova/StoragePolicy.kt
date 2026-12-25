package com.openlegend.rpnova

enum class StorageKind {
    INTERNAL,
    SD_CARD,
    APP_PRIVATE,
}

data class SavedLocation(
    val rootPath: String,
    val kind: StorageKind,
)

data class StorageCandidate(
    val kind: StorageKind,
    val rootPath: String,
    val displayName: String,
    val availableBytes: Long,
    val hasCompleteData: Boolean,
    val latestSaveEpochMs: Long?,
)

sealed class StartupDecision {
    data class LaunchGame(val rootPath: String, val kind: StorageKind) : StartupDecision()
    data class MissingSdCard(val savedPath: String) : StartupDecision()
    data class ChooseExistingData(val candidates: List<StorageCandidate>) : StartupDecision()
    data class ChooseNewLocation(val candidates: List<StorageCandidate>) : StartupDecision()
    data class SelectSourceFolder(val target: StorageCandidate) : StartupDecision()
}

object StoragePolicy {
    // Extra safety margin beyond copied data size for saves, logs, cache, and backups.
    const val SPACE_SAFETY_MARGIN_BYTES: Long = 32L * 1024L * 1024L
    const val DEFAULT_SD_CARD_LABEL = "記憶卡"

    private val VOLUME_SERIAL_REGEX = Regex("^[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}$")
    private val GUID_UUID_REGEX = Regex("^[0-9A-Fa-f]{8}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{12}$")
    private val HEX_SERIAL_REGEX = Regex("^[0-9A-Fa-f]{8,}$")
    private val GENERIC_SD_DESCRIPTIONS = setOf(
        "sd card",
        "sd卡",
        "sd 卡",
        "記憶卡",
        "存储卡",
        "儲存卡",
        "microsd",
        "microsd card",
        "tf card",
        "tf卡",
        "tf 卡",
        "external storage",
        "portable storage",
        "removable storage",
        "usb storage",
        "unknown",
    )

    fun formatSdCardDisplayName(
        rawDescription: String?,
        uuid: String?,
        directoryName: String?,
    ): String {
        val trimmed = rawDescription?.trim().orEmpty()
        if (trimmed.isEmpty()) return DEFAULT_SD_CARD_LABEL
        if (!uuid.isNullOrBlank() && trimmed.equals(uuid.trim(), ignoreCase = true)) {
            return DEFAULT_SD_CARD_LABEL
        }
        if (!directoryName.isNullOrBlank() && trimmed.equals(directoryName.trim(), ignoreCase = true)) {
            return DEFAULT_SD_CARD_LABEL
        }
        if (
            VOLUME_SERIAL_REGEX.matches(trimmed) ||
            GUID_UUID_REGEX.matches(trimmed) ||
            HEX_SERIAL_REGEX.matches(trimmed)
        ) {
            return DEFAULT_SD_CARD_LABEL
        }
        if (trimmed.lowercase() in GENERIC_SD_DESCRIPTIONS) {
            return DEFAULT_SD_CARD_LABEL
        }
        return "$DEFAULT_SD_CARD_LABEL（$trimmed）"
    }

    fun selectSourceFolderTitle(hasLocationStep: Boolean): String {
        return if (hasLocationStep) "第 2 步：原版遊戲檔案在哪裡？" else "原版遊戲檔案在哪裡？"
    }

    fun destinationWillCopyLine(target: StorageCandidate): String {
        return "將會複製到：${target.displayName}"
    }

    fun destinationCopyingLine(target: StorageCandidate): String {
        return "正在複製到：${target.displayName}"
    }

    fun normalizeAndroidStoragePath(path: String): String {
        var cleaned = path.trim().replace('\\', '/')
        while (cleaned.contains("//")) {
            cleaned = cleaned.replace("//", "/")
        }
        cleaned = cleaned.trimEnd('/')
        if (cleaned.isEmpty()) return "/"
        if (cleaned == "/sdcard") {
            cleaned = "/storage/emulated/0"
        } else if (cleaned.startsWith("/sdcard/")) {
            cleaned = "/storage/emulated/0/" + cleaned.removePrefix("/sdcard/")
        }
        return cleaned.lowercase()
    }

    fun isSameDirectoryPath(sourcePath: String?, targetPath: String): Boolean {
        if (sourcePath.isNullOrBlank()) return false
        return normalizeAndroidStoragePath(sourcePath) == normalizeAndroidStoragePath(targetPath)
    }

    fun requiredBytesWithMargin(copyBytes: Long): Long {
        val safeCopy = copyBytes.coerceAtLeast(0L)
        return safeCopy + SPACE_SAFETY_MARGIN_BYTES
    }

    fun hasSufficientSpace(availableBytes: Long, copyBytes: Long): Boolean {
        return availableBytes >= requiredBytesWithMargin(copyBytes)
    }

    fun inferStorageKind(rootPath: String, appPrivatePath: String): StorageKind {
        val normRoot = normalizeAndroidStoragePath(rootPath)
        val normPrivate = normalizeAndroidStoragePath(appPrivatePath)
        if (normRoot == normPrivate || normRoot.startsWith("$normPrivate/")) {
            return StorageKind.APP_PRIVATE
        }
        if (normRoot.startsWith("/storage/emulated/0")) {
            return StorageKind.INTERNAL
        }
        if (normRoot.startsWith("/storage/")) {
            return StorageKind.SD_CARD
        }
        return StorageKind.INTERNAL
    }

    fun resolveStartupDecision(
        saved: SavedLocation?,
        internal: StorageCandidate,
        sdCards: List<StorageCandidate>,
        legacyAppPrivate: StorageCandidate?,
        supportsSdCard: Boolean,
    ): StartupDecision {
        val effectiveSdCards = if (supportsSdCard) sdCards else emptyList()

        if (saved != null) {
            when (saved.kind) {
                StorageKind.SD_CARD -> {
                    val matched = effectiveSdCards.firstOrNull {
                        isSameDirectoryPath(it.rootPath, saved.rootPath)
                    }
                    if (matched == null) {
                        return StartupDecision.MissingSdCard(saved.rootPath)
                    }
                    return if (matched.hasCompleteData) {
                        StartupDecision.LaunchGame(matched.rootPath, StorageKind.SD_CARD)
                    } else {
                        StartupDecision.SelectSourceFolder(matched)
                    }
                }
                StorageKind.INTERNAL -> {
                    if (internal.hasCompleteData) {
                        return StartupDecision.LaunchGame(internal.rootPath, StorageKind.INTERNAL)
                    }
                }
                StorageKind.APP_PRIVATE -> {
                    if (legacyAppPrivate != null && legacyAppPrivate.hasCompleteData) {
                        return StartupDecision.LaunchGame(
                            legacyAppPrivate.rootPath,
                            StorageKind.APP_PRIVATE,
                        )
                    }
                }
            }
        }

        val allPossible = buildList {
            add(internal)
            addAll(effectiveSdCards)
            if (legacyAppPrivate != null) {
                add(legacyAppPrivate)
            }
        }

        val ready = allPossible.filter { it.hasCompleteData }
        if (ready.size == 1) {
            return StartupDecision.LaunchGame(ready[0].rootPath, ready[0].kind)
        }
        if (ready.size >= 2) {
            return StartupDecision.ChooseExistingData(ready)
        }

        // No complete data anywhere. Never offer legacy APP_PRIVATE as a new option.
        return if (effectiveSdCards.isNotEmpty()) {
            StartupDecision.ChooseNewLocation(listOf(internal) + effectiveSdCards)
        } else {
            StartupDecision.SelectSourceFolder(internal)
        }
    }
}
