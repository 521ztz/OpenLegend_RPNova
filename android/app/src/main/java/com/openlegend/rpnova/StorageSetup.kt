package com.openlegend.rpnova

import android.Manifest
import android.content.Context
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.os.Environment
import android.os.StatFs
import android.os.storage.StorageManager
import android.provider.DocumentsContract
import androidx.documentfile.provider.DocumentFile
import java.io.File
import java.io.FileOutputStream

data class MountedSdCard(
    val root: File,
    val displayName: String,
)

data class DocumentTreeScanResult(
    val sourceLabel: String,
    val resolvedPath: String?,
    val audit: AssetAuditResult,
)

object StorageSetup {
    const val DATA_FOLDER_NAME = "OpenLegend"
    const val DEFAULT_SHARED_ROOT_PATH = "/sdcard/$DATA_FOLDER_NAME"
    const val EXTRA_ROOT_DIR = "com.openlegend.rpnova.ROOT_DIR"

    private const val PREFS_NAME = "openlegend_setup"
    private const val KEY_PREFERRED_ROOT = "preferred_root"
    private const val KEY_PREFERRED_KIND = "preferred_kind"
    private const val MOD_ASSET_PATH = "mods/original.toml"

    private val DEFAULT_CONFIG_TOML = """
        [paths]
        mod = "./mods/original.toml"

        [logging]
        level = "info"

        [input]
        name_entry = "modern"
        smooth_movement = true

        [display]
        # width = 426
        # height = 320
    """.trimIndent() + "\n"

    fun sharedRoot(): File = File("/sdcard", DATA_FOLDER_NAME)

    fun appPrivateRoot(context: Context): File {
        val base = context.getExternalFilesDir(null) ?: context.filesDir
        return File(base, DATA_FOLDER_NAME)
    }

    fun supportsSdCardSelection(): Boolean = Build.VERSION.SDK_INT >= Build.VERSION_CODES.R

    fun hasAllFilesAccess(): Boolean {
        return if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            Environment.isExternalStorageManager()
        } else {
            false
        }
    }

    fun hasStoragePermission(context: Context): Boolean {
        return if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            Environment.isExternalStorageManager()
        } else {
            val readOk = context.checkSelfPermission(Manifest.permission.READ_EXTERNAL_STORAGE) ==
                PackageManager.PERMISSION_GRANTED
            val writeOk = context.checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE) ==
                PackageManager.PERMISSION_GRANTED
            readOk && writeOk
        }
    }

    fun savedPreferredRootPath(context: Context): String? {
        return context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .getString(KEY_PREFERRED_ROOT, null)
            ?.takeIf { it.isNotBlank() }
    }

    fun loadSavedLocation(context: Context): SavedLocation? {
        val prefs = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
        val rootPath = prefs.getString(KEY_PREFERRED_ROOT, null)?.takeIf { it.isNotBlank() }
            ?: return null
        val kindName = prefs.getString(KEY_PREFERRED_KIND, null)
        val kind = kindName?.let { runCatching { StorageKind.valueOf(it) }.getOrNull() }
            ?: StoragePolicy.inferStorageKind(rootPath, appPrivateRoot(context).absolutePath)
        return SavedLocation(rootPath = rootPath, kind = kind)
    }

    fun savePreferredLocation(context: Context, root: File, kind: StorageKind) {
        context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .edit()
            .putString(KEY_PREFERRED_ROOT, root.absolutePath)
            .putString(KEY_PREFERRED_KIND, kind.name)
            .apply()
    }

    fun hasCompleteGameData(root: File): Boolean {
        val dataDir = File(root, SafeDataCopier.DATA_DIR_NAME)
        if (!dataDir.isDirectory) return false
        val names = dataDir.list()?.toList() ?: return false
        return GameAssetManifest.hasAllRequiredFiles(names)
    }

    fun queryMountedSdCards(context: Context): List<MountedSdCard> {
        if (!supportsSdCardSelection()) {
            return emptyList()
        }
        val cards = mutableListOf<MountedSdCard>()
        val seenNormalized = mutableSetOf<String>()

        val storageManager = context.getSystemService(Context.STORAGE_SERVICE) as? StorageManager
        if (storageManager != null) {
            for (volume in storageManager.storageVolumes) {
                if (volume.isPrimary || !volume.isRemovable) continue
                if (volume.state != Environment.MEDIA_MOUNTED) continue
                val dir = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                    volume.directory
                } else {
                    null
                } ?: continue
                val candidate = File(dir, DATA_FOLDER_NAME)
                val norm = StoragePolicy.normalizeAndroidStoragePath(candidate.absolutePath)
                if (seenNormalized.add(norm)) {
                    val rawDesc = runCatching { volume.getDescription(context) }.getOrNull()
                    val uuid = runCatching { volume.uuid }.getOrNull()
                    val displayName = StoragePolicy.formatSdCardDisplayName(rawDesc, uuid, dir.name)
                    cards.add(MountedSdCard(root = candidate, displayName = displayName))
                }
            }
        }

        // Secondary fallback via getExternalFilesDirs(null) in case a ROM omits volume.directory.
        if (cards.isEmpty()) {
            val externalDirs = context.getExternalFilesDirs(null)
            for (index in 1 until externalDirs.size) {
                val extDir = externalDirs[index] ?: continue
                val volumeRoot = extractVolumeRoot(extDir) ?: continue
                val candidate = File(volumeRoot, DATA_FOLDER_NAME)
                val norm = StoragePolicy.normalizeAndroidStoragePath(candidate.absolutePath)
                if (seenNormalized.add(norm)) {
                    cards.add(
                        MountedSdCard(
                            root = candidate,
                            displayName = StoragePolicy.DEFAULT_SD_CARD_LABEL,
                        ),
                    )
                }
            }
        }

        return cards
    }

    fun queryMountedSdCardRoots(context: Context): List<File> =
        queryMountedSdCards(context).map { it.root }

    private fun extractVolumeRoot(externalFilesDir: File): File? {
        val marker = "/Android/data/"
        val path = externalFilesDir.absolutePath
        val markerIndex = path.indexOf(marker)
        if (markerIndex <= 0) return null
        val rootPath = path.substring(0, markerIndex)
        return File(rootPath).takeIf { it.isDirectory && it.canRead() }
    }

    fun availableBytesFor(targetDir: File): Long {
        var cursor: File? = targetDir
        while (cursor != null && !cursor.exists()) {
            cursor = cursor.parentFile
        }
        val probe = cursor ?: return 0L
        return runCatching {
            val stat = StatFs(probe.absolutePath)
            stat.availableBytes
        }.getOrDefault(0L)
    }

    fun latestSaveTimestampMillis(root: File): Long? {
        val saveDirs = listOf(
            File(root, "save"),
            File(root, "save/autosave/current"),
        )
        var latest: Long? = null
        for (dir in saveDirs) {
            if (!dir.isDirectory) continue
            val files = dir.listFiles() ?: continue
            for (file in files) {
                if (!file.isFile) continue
                val name = file.name.lowercase()
                val isSaveFile = name.endsWith(".grp") || name.endsWith(".toml")
                if (!isSaveFile) continue
                val mtime = file.lastModified()
                if (mtime > 0L && (latest == null || mtime > latest)) {
                    latest = mtime
                }
            }
        }
        return latest
    }

    fun buildStorageCandidate(kind: StorageKind, root: File, displayName: String): StorageCandidate {
        return StorageCandidate(
            kind = kind,
            rootPath = root.absolutePath,
            displayName = displayName,
            availableBytes = availableBytesFor(root),
            hasCompleteData = hasCompleteGameData(root),
            latestSaveEpochMs = latestSaveTimestampMillis(root),
        )
    }

    fun evaluateStartupDecision(context: Context): StartupDecision {
        val saved = loadSavedLocation(context)
        val internal = buildStorageCandidate(
            kind = StorageKind.INTERNAL,
            root = sharedRoot(),
            displayName = "機內儲存空間",
        )
        val mountedSdCards = queryMountedSdCards(context)
        val nameCounts = mountedSdCards.groupingBy { it.displayName }.eachCount()
        val nameSeen = mutableMapOf<String, Int>()
        val sdCards = mountedSdCards.map { card ->
            val count = nameCounts[card.displayName] ?: 1
            val label = if (count > 1) {
                val nextIndex = (nameSeen[card.displayName] ?: 0) + 1
                nameSeen[card.displayName] = nextIndex
                "${card.displayName} $nextIndex"
            } else {
                card.displayName
            }
            buildStorageCandidate(
                kind = StorageKind.SD_CARD,
                root = card.root,
                displayName = label,
            )
        }
        val legacyPrivateRoot = appPrivateRoot(context)
        val legacyPrivate = if (hasCompleteGameData(legacyPrivateRoot)) {
            buildStorageCandidate(
                kind = StorageKind.APP_PRIVATE,
                root = legacyPrivateRoot,
                displayName = "舊版 App 專用空間",
            )
        } else {
            null
        }
        return StoragePolicy.resolveStartupDecision(
            saved = saved,
            internal = internal,
            sdCards = sdCards,
            legacyAppPrivate = legacyPrivate,
            supportsSdCard = supportsSdCardSelection(),
        )
    }

    fun bootstrapRootFiles(context: Context, root: File): Result<Unit> {
        return runCatching {
            val dataDir = File(root, SafeDataCopier.DATA_DIR_NAME)
            val saveDir = File(root, "save")
            val logsDir = File(root, "logs")
            val modsDir = File(root, "mods")
            dataDir.mkdirs()
            saveDir.mkdirs()
            logsDir.mkdirs()
            modsDir.mkdirs()

            val modFile = File(modsDir, "original.toml")
            if (!modFile.exists()) {
                context.assets.open(MOD_ASSET_PATH).use { input ->
                    FileOutputStream(modFile).use { output ->
                        input.copyTo(output)
                    }
                }
            }

            val configFile = File(root, "openlegend.toml")
            if (!configFile.exists()) {
                configFile.writeText(DEFAULT_CONFIG_TOML, Charsets.UTF_8)
            }
        }
    }

    fun scanDocumentTree(context: Context, treeUri: Uri): Result<DocumentTreeScanResult> {
        return runCatching {
            val pickedRoot = DocumentFile.fromTreeUri(context, treeUri)
                ?: throw IllegalArgumentException("無法讀取所選資料夾")

            val baseResolvedPath = resolveTreeBasePath(treeUri)
            val candidates = mutableListOf<DirectoryScanCandidate>()
            collectCandidates(
                dir = pickedRoot,
                depth = 0,
                maxDepth = 2,
                relativeSegments = emptyList(),
                baseResolvedPath = baseResolvedPath,
                out = candidates,
            )

            val best = GameAssetManifest.selectBestSourceDirectory(candidates)
                ?: throw IllegalArgumentException("所選資料夾內沒有可檢查的檔案")

            val audit = GameAssetManifest.inspectFileEntries(best.files)
            DocumentTreeScanResult(
                sourceLabel = best.pathLabel,
                resolvedPath = best.resolvedPath,
                audit = audit,
            )
        }
    }

    private fun collectCandidates(
        dir: DocumentFile,
        depth: Int,
        maxDepth: Int,
        relativeSegments: List<String>,
        baseResolvedPath: String?,
        out: MutableList<DirectoryScanCandidate>,
    ) {
        val children = runCatching { dir.listFiles() }.getOrDefault(emptyArray())
        val files = children
            .filter { it.isFile && !it.name.isNullOrBlank() }
            .map { doc ->
                SourceFileInfo(
                    id = doc.uri.toString(),
                    name = doc.name!!,
                    sizeBytes = doc.length(),
                )
            }

        val label = if (relativeSegments.isEmpty()) {
            dir.name ?: "所選資料夾"
        } else {
            relativeSegments.joinToString("/")
        }
        val resolvedPath = baseResolvedPath?.let { base ->
            if (relativeSegments.isEmpty()) base else "$base/${relativeSegments.joinToString("/")}"
        }
        out.add(
            DirectoryScanCandidate(
                depth = depth,
                pathLabel = label,
                resolvedPath = resolvedPath,
                files = files,
            ),
        )

        if (depth >= maxDepth) {
            return
        }
        for (child in children) {
            if (!child.isDirectory) continue
            val childName = child.name ?: continue
            collectCandidates(
                dir = child,
                depth = depth + 1,
                maxDepth = maxDepth,
                relativeSegments = relativeSegments + childName,
                baseResolvedPath = baseResolvedPath,
                out = out,
            )
        }
    }

    private fun resolveTreeBasePath(treeUri: Uri): String? {
        if (treeUri.authority != "com.android.externalstorage.documents") {
            return null
        }
        val docId = runCatching { DocumentsContract.getTreeDocumentId(treeUri) }.getOrNull()
            ?: return null
        val colon = docId.indexOf(':')
        if (colon < 0) return null
        val volume = docId.substring(0, colon)
        val relPath = docId.substring(colon + 1).trim('/')
        val rootPrefix = if (volume.equals("primary", ignoreCase = true)) {
            "/storage/emulated/0"
        } else {
            "/storage/$volume"
        }
        return if (relPath.isEmpty()) rootPrefix else "$rootPrefix/$relPath"
    }
}
