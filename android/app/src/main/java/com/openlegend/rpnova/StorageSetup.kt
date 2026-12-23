package com.openlegend.rpnova

import android.content.Context
import android.net.Uri
import android.os.Build
import android.os.Environment
import androidx.documentfile.provider.DocumentFile
import java.io.File
import java.io.FileOutputStream

object StorageSetup {
    const val DEFAULT_SHARED_ROOT_PATH = "/sdcard/OpenLegend"
    const val EXTRA_ROOT_DIR = "com.openlegend.rpnova.ROOT_DIR"

    private const val PREFS_NAME = "openlegend_setup"
    private const val KEY_PREFERRED_ROOT = "preferred_root"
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

    fun sharedRoot(): File = File(DEFAULT_SHARED_ROOT_PATH)

    fun appPrivateRoot(context: Context): File {
        val base = context.getExternalFilesDir(null) ?: context.filesDir
        return File(base, "OpenLegend")
    }

    fun hasAllFilesAccess(): Boolean {
        return if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            Environment.isExternalStorageManager()
        } else {
            true
        }
    }

    fun hasRequiredDosFiles(dataDir: File): Boolean {
        if (!dataDir.isDirectory) return false
        val names = dataDir.list()?.map { it.lowercase() }?.toSet() ?: return false
        return names.contains("z.com") && names.contains("z.dat")
    }

    fun savePreferredRoot(context: Context, root: File) {
        context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .edit()
            .putString(KEY_PREFERRED_ROOT, root.absolutePath)
            .apply()
    }

    fun resolveReadyRoot(context: Context): File? {
        val candidates = mutableListOf<File>()
        val savedPath = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .getString(KEY_PREFERRED_ROOT, null)
        if (!savedPath.isNullOrBlank()) {
            val saved = File(savedPath)
            if (isAccessibleRoot(context, saved)) {
                candidates.add(saved)
            }
        }
        if (hasAllFilesAccess()) {
            candidates.add(sharedRoot())
        }
        candidates.add(appPrivateRoot(context))

        return candidates.distinctBy { it.absolutePath }
            .firstOrNull { hasRequiredDosFiles(File(it, "data")) }
    }

    private fun isAccessibleRoot(context: Context, root: File): Boolean {
        val privatePath = appPrivateRoot(context).absolutePath
        return root.absolutePath.startsWith(privatePath) || hasAllFilesAccess()
    }

    fun bootstrapRootFiles(context: Context, root: File): Result<Unit> {
        return runCatching {
            val dataDir = File(root, "data")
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

    fun copyDocumentTreeToData(
        context: Context,
        treeUri: Uri,
        targetDataDir: File,
        onProgress: (copied: Int, total: Int, name: String) -> Unit,
    ): Result<Int> {
        return runCatching {
            val pickedRoot = DocumentFile.fromTreeUri(context, treeUri)
                ?: throw IllegalArgumentException("無法讀取所選資料夾")

            val sourceDir = findDataDirectory(pickedRoot)
                ?: throw IllegalArgumentException("資料夾內找不到 Z.COM 與 Z.DAT，請選擇原版金庸群俠傳 DOS 檔案資料夾")

            val files = sourceDir.listFiles().filter { it.isFile && !it.name.isNullOrBlank() }
            if (files.isEmpty()) {
                throw IllegalArgumentException("所選資料夾內沒有檔案")
            }
            if (!targetDataDir.exists() && !targetDataDir.mkdirs()) {
                throw IllegalStateException("無法建立目標資料夾：${targetDataDir.absolutePath}")
            }

            var copied = 0
            val total = files.size
            for (doc in files) {
                val fileName = doc.name ?: continue
                onProgress(copied, total, fileName)
                val dest = File(targetDataDir, fileName)
                val input = context.contentResolver.openInputStream(doc.uri)
                    ?: throw IllegalStateException("無法開啟檔案：$fileName")
                input.use { src ->
                    FileOutputStream(dest).use { dst ->
                        src.copyTo(dst)
                    }
                }
                copied += 1
            }

            if (!hasRequiredDosFiles(targetDataDir)) {
                throw IllegalStateException("複製完成後仍缺少 Z.COM 或 Z.DAT")
            }
            copied
        }
    }

    private fun findDataDirectory(dir: DocumentFile): DocumentFile? {
        if (containsRequiredDosFiles(dir)) {
            return dir
        }
        for (child in dir.listFiles()) {
            if (child.isDirectory && containsRequiredDosFiles(child)) {
                return child
            }
        }
        return null
    }

    private fun containsRequiredDosFiles(dir: DocumentFile): Boolean {
        val names = dir.listFiles()
            .filter { it.isFile }
            .mapNotNull { it.name?.lowercase() }
            .toSet()
        return names.contains("z.com") && names.contains("z.dat")
    }
}
