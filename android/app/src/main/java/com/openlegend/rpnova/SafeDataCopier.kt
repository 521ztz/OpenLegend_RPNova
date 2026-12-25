package com.openlegend.rpnova

import java.io.File
import java.io.FileOutputStream
import java.io.InputStream

typealias SourceStreamOpener = (SourceFileInfo) -> InputStream

sealed class CopyOutcome {
    data class Success(val copiedCount: Int, val copiedBytes: Long) : CopyOutcome()
    data object SameAsDestination : CopyOutcome()
    data object Cancelled : CopyOutcome()
    data class Failed(val message: String) : CopyOutcome()
}

object SafeDataCopier {
    const val DATA_DIR_NAME = "data"
    const val STAGING_DIR_NAME = "data.staging"
    const val OLD_BACKUP_DIR_NAME = "data.old"

    fun copyToDataSafely(
        targetRoot: File,
        sourceResolvedPath: String?,
        filesToCopy: List<PlannedCopyFile>,
        openStream: SourceStreamOpener,
        isCancelled: () -> Boolean = { false },
        onProgress: (copiedCount: Int, totalCount: Int, fileName: String, copiedBytes: Long, totalBytes: Long) -> Unit = { _, _, _, _, _ -> },
    ): CopyOutcome {
        val targetDataDir = File(targetRoot, DATA_DIR_NAME)
        val stagingDir = File(targetRoot, STAGING_DIR_NAME)
        val backupOldDir = File(targetRoot, OLD_BACKUP_DIR_NAME)

        if (isSameAsTargetData(sourceResolvedPath, targetDataDir)) {
            return CopyOutcome.SameAsDestination
        }

        if (filesToCopy.isEmpty()) {
            return CopyOutcome.Failed("沒有符合清單的遊戲檔案可供複製")
        }

        // Reject incomplete plan before touching disk.
        val plannedRequired = filesToCopy.map { it.canonicalName }
        if (!GameAssetManifest.hasAllRequiredFiles(plannedRequired)) {
            return CopyOutcome.Failed("缺少必要遊戲檔案，無法開始複製")
        }

        if (!targetRoot.exists() && !targetRoot.mkdirs()) {
            return CopyOutcome.Failed("無法建立目標資料夾：${targetRoot.absolutePath}")
        }

        // Clean any interrupted staging directory from a previous attempt.
        if (stagingDir.exists() && !stagingDir.deleteRecursively()) {
            return CopyOutcome.Failed("無法清除先前未完成的暫存資料夾")
        }
        if (!stagingDir.mkdirs()) {
            return CopyOutcome.Failed("無法建立暫存資料夾：${stagingDir.absolutePath}")
        }

        val totalCount = filesToCopy.size
        val totalBytesEstimate = filesToCopy.sumOf { it.source.sizeBytes.coerceAtLeast(0L) }
        val writtenSizes = linkedMapOf<String, Long>()
        var copiedCount = 0
        var copiedBytes = 0L
        val buffer = ByteArray(64 * 1024)

        try {
            for (item in filesToCopy) {
                if (isCancelled()) {
                    stagingDir.deleteRecursively()
                    return CopyOutcome.Cancelled
                }

                onProgress(copiedCount, totalCount, item.canonicalName, copiedBytes, totalBytesEstimate)

                val destFile = File(stagingDir, item.canonicalName)
                var fileWritten = 0L
                val input = openStream(item.source)
                input.use { src ->
                    FileOutputStream(destFile).use { dst ->
                        while (true) {
                            if (isCancelled()) {
                                throw CopyCancelledException()
                            }
                            val read = src.read(buffer)
                            if (read < 0) break
                            if (read > 0) {
                                dst.write(buffer, 0, read)
                                fileWritten += read
                                copiedBytes += read
                            }
                        }
                        dst.fd.sync()
                    }
                }

                if (fileWritten <= 0L) {
                    stagingDir.deleteRecursively()
                    return CopyOutcome.Failed("檔案為空：${item.canonicalName}")
                }
                if (item.source.sizeBytes > 0L && fileWritten != item.source.sizeBytes) {
                    stagingDir.deleteRecursively()
                    return CopyOutcome.Failed(
                        "檔案大小不符：${item.canonicalName}（預期 ${item.source.sizeBytes} 位元組，實際 $fileWritten 位元組）",
                    )
                }

                writtenSizes[item.canonicalName] = fileWritten
                copiedCount += 1
                onProgress(copiedCount, totalCount, item.canonicalName, copiedBytes, totalBytesEstimate)
            }

            // Verify staging folder contents before replacing target data/.
            val stagedNames = stagingDir.list()?.toList().orEmpty()
            if (stagedNames.size != filesToCopy.size) {
                stagingDir.deleteRecursively()
                return CopyOutcome.Failed(
                    "暫存資料夾檔案數量不符（預期 ${filesToCopy.size}，實際 ${stagedNames.size}）",
                )
            }
            if (!GameAssetManifest.hasAllRequiredFiles(stagedNames)) {
                stagingDir.deleteRecursively()
                return CopyOutcome.Failed("暫存資料夾驗證失敗：缺少必要檔案")
            }
            for ((canonicalName, expectedWritten) in writtenSizes) {
                val stagedFile = File(stagingDir, canonicalName)
                if (!stagedFile.isFile || stagedFile.length() != expectedWritten) {
                    stagingDir.deleteRecursively()
                    return CopyOutcome.Failed("暫存檔案核對失敗：$canonicalName")
                }
            }

            // Swap staging -> data only after complete verification.
            var movedOldAside = false
            if (targetDataDir.exists()) {
                if (backupOldDir.exists()) {
                    backupOldDir.deleteRecursively()
                }
                if (!targetDataDir.renameTo(backupOldDir)) {
                    stagingDir.deleteRecursively()
                    return CopyOutcome.Failed("無法安全更換現有資料夾（保留原有檔案）")
                }
                movedOldAside = true
            }

            if (!stagingDir.renameTo(targetDataDir)) {
                if (movedOldAside) {
                    backupOldDir.renameTo(targetDataDir)
                }
                stagingDir.deleteRecursively()
                return CopyOutcome.Failed("無法將暫存資料夾切換為正式資料夾（已還原原有檔案）")
            }

            if (movedOldAside) {
                backupOldDir.deleteRecursively()
            }

            return CopyOutcome.Success(copiedCount = copiedCount, copiedBytes = copiedBytes)
        } catch (_: CopyCancelledException) {
            stagingDir.deleteRecursively()
            return CopyOutcome.Cancelled
        } catch (ex: Exception) {
            stagingDir.deleteRecursively()
            return CopyOutcome.Failed(ex.message ?: "複製時發生未知錯誤")
        }
    }

    private fun isSameAsTargetData(sourceResolvedPath: String?, targetDataDir: File): Boolean {
        if (sourceResolvedPath.isNullOrBlank()) return false
        if (StoragePolicy.isSameDirectoryPath(sourceResolvedPath, targetDataDir.absolutePath)) {
            return true
        }
        return runCatching {
            val srcCanonical = File(sourceResolvedPath).canonicalPath
            val dstCanonical = targetDataDir.canonicalPath
            StoragePolicy.isSameDirectoryPath(srcCanonical, dstCanonical)
        }.getOrDefault(false)
    }

    private class CopyCancelledException : RuntimeException()
}
