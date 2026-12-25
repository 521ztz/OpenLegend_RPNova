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
