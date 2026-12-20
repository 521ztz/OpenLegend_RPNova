package com.openlegend.rpnova

import android.app.Activity
import android.content.Intent
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.StateListDrawable
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.provider.Settings
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.widget.Button
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import java.io.File
import java.util.concurrent.Executors

class LauncherActivity : Activity() {
    companion object {
        private const val REQUEST_OPEN_TREE = 1001
    }

    private val ioExecutor = Executors.newSingleThreadExecutor()
    private lateinit var statusView: TextView
    private lateinit var progressView: TextView
    private lateinit var btnAllFiles: Button
    private lateinit var btnImportFolder: Button
    private lateinit var btnRetry: Button
    private var busy = false

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        if (tryLaunchGame()) {
            return
        }
        setContentView(buildContentView())
        updateStatus()
    }

    override fun onResume() {
        super.onResume()
        if (!busy && tryLaunchGame()) {
            return
        }
        if (::statusView.isInitialized) {
            updateStatus()
        }
    }

    override fun onDestroy() {
        ioExecutor.shutdownNow()
        super.onDestroy()
    }

    @Deprecated("Deprecated in Java")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode == REQUEST_OPEN_TREE && resultCode == RESULT_OK) {
            val uri = data?.data ?: return
            importFolderToAppStorage(uri)
        }
    }

    private fun tryLaunchGame(): Boolean {
        val readyRoot = StorageSetup.resolveReadyRoot(this) ?: return false
        val bootstrapResult = StorageSetup.bootstrapRootFiles(this, readyRoot)
        if (bootstrapResult.isFailure) {
            if (::progressView.isInitialized) {
                progressView.text = "初始化設定檔失敗：${bootstrapResult.exceptionOrNull()?.message}"
            }
            return false
        }
        StorageSetup.savePreferredRoot(this, readyRoot)
        val intent = Intent(this, OpenLegendActivity::class.java).apply {
            putExtra(StorageSetup.EXTRA_ROOT_DIR, readyRoot.absolutePath)
        }
        startActivity(intent)
        finish()
        return true
    }

    private fun updateStatus() {
        val allFiles = StorageSetup.hasAllFilesAccess()
        val sharedData = File(StorageSetup.sharedRoot(), "data")
        val privateData = File(StorageSetup.appPrivateRoot(this), "data")
        val sharedReady = allFiles && StorageSetup.hasRequiredDosFiles(sharedData)
        val privateReady = StorageSetup.hasRequiredDosFiles(privateData)

        btnAllFiles.isEnabled = !busy && Build.VERSION.SDK_INT >= Build.VERSION_CODES.R
        btnImportFolder.isEnabled = !busy
        btnRetry.isEnabled = !busy

        statusView.text = buildString {
            appendLine("找不到原版遊戲資料（需要 Z.COM 與 Z.DAT）。")
            appendLine()
            appendLine("方法一（建議）：授予「所有檔案存取權」，把原版 DOS 資料夾內所有檔案放入：")
            appendLine("  ${sharedData.absolutePath}")
            appendLine("目前權限：${if (allFiles) "已授權" else "未授權"}")
            appendLine("預設資料夾：${if (sharedReady) "已找到 Z.COM / Z.DAT" else "未找到資料"}")
            appendLine()
            appendLine("方法二：唔想開放全部檔案權限，可直接用下面按鈕選擇原版資料夾，複製到 App 專用空間：")
            appendLine("  ${privateData.absolutePath}")
            append("App 專用空間：${if (privateReady) "已找到 Z.COM / Z.DAT" else "尚未匯入"}")
        }
    }

    private fun openAllFilesPermissionSettings() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) {
            return
        }
        val intent = Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION).apply {
            data = Uri.parse("package:$packageName")
        }
        runCatching {
            startActivity(intent)
        }.onFailure {
            startActivity(Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION))
        }
    }

    private fun openFolderPicker() {
        val intent = Intent(Intent.ACTION_OPEN_DOCUMENT_TREE).apply {
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
        }
        startActivityForResult(intent, REQUEST_OPEN_TREE)
    }

    private fun importFolderToAppStorage(treeUri: Uri) {
        busy = true
        updateStatus()
        progressView.text = "正在掃描資料夾……"

        val targetRoot = StorageSetup.appPrivateRoot(this)
        val targetData = File(targetRoot, "data")
        ioExecutor.execute {
            val result = StorageSetup.copyDocumentTreeToData(
                context = this,
                treeUri = treeUri,
                targetDataDir = targetData,
            ) { copied, total, name ->
                runOnUiThread {
                    progressView.text = "正在複製 ($copied/$total)：$name"
                }
            }

            runOnUiThread {
                busy = false
                if (result.isSuccess) {
                    val count = result.getOrDefault(0)
                    progressView.text = "已複製 $count 個檔案，正在啟動……"
                    StorageSetup.savePreferredRoot(this, targetRoot)
                    if (!tryLaunchGame()) {
                        updateStatus()
                    }
                } else {
                    val msg = result.exceptionOrNull()?.message ?: "未知錯誤"
                    progressView.text = "匯入失敗：$msg"
                    updateStatus()
                }
            }
        }
    }

    private fun buildContentView(): View {
        val padH = dp(28)
        val padV = dp(20)

        val scroll = ScrollView(this).apply {
            setBackgroundColor(Color.parseColor("#11161D"))
            isFillViewport = true
        }

        val container = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(padH, padV, padH, padV)
            layoutParams = ViewGroup.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT,
            )
        }

        val title = TextView(this).apply {
            text = "OpenLegend — 首次設定"
            textSize = 22f
            typeface = Typeface.DEFAULT_BOLD
            setTextColor(Color.parseColor("#F2D18A"))
            setPadding(0, 0, 0, dp(10))
        }

        statusView = TextView(this).apply {
            textSize = 14f
            setTextColor(Color.parseColor("#DCE3EC"))
            setLineSpacing(dp(3).toFloat(), 1f)
            setPadding(dp(14), dp(12), dp(14), dp(12))
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#1B232E"))
                cornerRadius = dp(8).toFloat()
                setStroke(dp(1), Color.parseColor("#334154"))
            }
        }

        progressView = TextView(this).apply {
            textSize = 13f
            setTextColor(Color.parseColor("#8ED2B5"))
            setPadding(0, dp(10), 0, dp(10))
            text = ""
        }

        val buttonRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.START
        }

        btnAllFiles = makeButton("1. 授予所有檔案存取權") {
            openAllFilesPermissionSettings()
        }
        btnImportFolder = makeButton("2. 選擇資料夾並複製") {
            openFolderPicker()
        }
        btnRetry = makeButton("重新檢查並啟動") {
            if (!tryLaunchGame()) {
                progressView.text = "仍未找到 Z.COM 與 Z.DAT。"
                updateStatus()
            }
        }

        val btnParams = LinearLayout.LayoutParams(
            0,
            ViewGroup.LayoutParams.WRAP_CONTENT,
            1f,
        ).apply {
            marginEnd = dp(10)
        }
        val lastBtnParams = LinearLayout.LayoutParams(
            0,
            ViewGroup.LayoutParams.WRAP_CONTENT,
            1f,
        )

        buttonRow.addView(btnAllFiles, btnParams)
        buttonRow.addView(btnImportFolder, btnParams)
        buttonRow.addView(btnRetry, lastBtnParams)

        container.addView(title)
        container.addView(statusView)
        container.addView(progressView)
        container.addView(buttonRow)
        scroll.addView(container)

        btnAllFiles.requestFocus()
        return scroll
    }

    private fun makeButton(label: String, onClick: () -> Unit): Button {
        return Button(this).apply {
            text = label
            isAllCaps = false
            isFocusable = true
            isFocusableInTouchMode = false
            textSize = 14f
            setTextColor(Color.WHITE)
            setPadding(dp(12), dp(12), dp(12), dp(12))
            background = StateListDrawable().apply {
                addState(
                    intArrayOf(android.R.attr.state_focused),
                    GradientDrawable().apply {
                        setColor(Color.parseColor("#355C8A"))
                        cornerRadius = dp(8).toFloat()
                        setStroke(dp(2), Color.parseColor("#F2D18A"))
                    },
                )
                addState(
                    intArrayOf(android.R.attr.state_pressed),
                    GradientDrawable().apply {
                        setColor(Color.parseColor("#2A4B72"))
                        cornerRadius = dp(8).toFloat()
                    },
                )
                addState(
                    intArrayOf(-android.R.attr.state_enabled),
                    GradientDrawable().apply {
                        setColor(Color.parseColor("#222831"))
                        cornerRadius = dp(8).toFloat()
                    },
                )
                addState(
                    intArrayOf(),
                    GradientDrawable().apply {
                        setColor(Color.parseColor("#243447"))
                        cornerRadius = dp(8).toFloat()
                        setStroke(dp(1), Color.parseColor("#476280"))
                    },
                )
            }
            setOnClickListener { onClick() }
        }
    }

    private fun dp(value: Int): Int {
        return (value * resources.displayMetrics.density).toInt()
    }
}
