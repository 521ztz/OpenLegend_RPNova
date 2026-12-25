package com.openlegend.rpnova

import android.Manifest
import android.app.Activity
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.ClipDrawable
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.LayerDrawable
import android.graphics.drawable.StateListDrawable
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.provider.Settings
import android.util.Log
import android.view.Gravity
import android.view.KeyEvent
import android.view.View
import android.view.ViewGroup
import android.widget.Button
import android.widget.LinearLayout
import android.widget.ProgressBar
import android.widget.ScrollView
import android.widget.TextView
import java.io.File
import java.io.IOException
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicBoolean

class LauncherActivity : Activity() {
    companion object {
        private const val REQUEST_OPEN_TREE = 1001
        private const val REQUEST_LEGACY_STORAGE = 1002
        private const val PERMISSION_POLL_INTERVAL_MS = 300L
        private const val PERMISSION_POLL_TIMEOUT_MS = 5L * 60L * 1000L
    }

    private sealed class ScreenState {
        data class Permission(val deniedReason: String? = null) : ScreenState()
        data class MissingSdCard(val savedPath: String) : ScreenState()
        data class ConfirmSwitchToInternal(val savedSdPath: String) : ScreenState()
        data class ChooseExistingData(val candidates: List<StorageCandidate>) : ScreenState()
        data class ChooseNewLocation(val candidates: List<StorageCandidate>) : ScreenState()
        data class SelectSourceFolder(
            val target: StorageCandidate,
            val canGoBackToLocation: Boolean,
        ) : ScreenState()
        data class Scanning(val target: StorageCandidate, val canGoBackToLocation: Boolean) : ScreenState()
        data class MissingRequiredFiles(
            val target: StorageCandidate,
            val canGoBackToLocation: Boolean,
            val missingRequired: List<String>,
            val sourceLabel: String,
        ) : ScreenState()
        data class MissingOptionalFiles(
            val target: StorageCandidate,
            val canGoBackToLocation: Boolean,
            val scan: DocumentTreeScanResult,
        ) : ScreenState()
        data class InsufficientSpace(
            val target: StorageCandidate,
            val canGoBackToLocation: Boolean,
            val requiredBytes: Long,
            val availableBytes: Long,
        ) : ScreenState()
        data class SameAsDestination(
            val target: StorageCandidate,
            val canGoBackToLocation: Boolean,
            val targetIsComplete: Boolean,
        ) : ScreenState()
        data class Copying(
            val target: StorageCandidate,
            val canGoBackToLocation: Boolean,
            val copiedCount: Int,
            val totalCount: Int,
            val currentName: String,
            val copiedBytes: Long,
            val totalBytes: Long,
        ) : ScreenState()
        data class ErrorMessage(
            val title: String,
            val detail: String,
            val returnTarget: StorageCandidate? = null,
            val canGoBackToLocation: Boolean = false,
        ) : ScreenState()
    }

    private val mainHandler = Handler(Looper.getMainLooper())
    private val ioExecutor = Executors.newSingleThreadExecutor()
    private var currentScreen: ScreenState = ScreenState.Permission()
    private var lastLocationCandidates: List<StorageCandidate> = emptyList()
    private var awaitingPermissionReturn = false
    private var permissionPollStartMs = 0L
    private var copyCancelled = AtomicBoolean(false)
    private var activeCopyBusy = false
    private var pendingBackConsumeUp = false
    private var copyProgressBar: ProgressBar? = null
    private var copyStatusText: TextView? = null
    private var copyDetailText: TextView? = null
    private var launchedGame = false

    private val permissionPollRunnable = object : Runnable {
        override fun run() {
            if (!awaitingPermissionReturn || isFinishing || isDestroyed) {
                stopPermissionWatch()
                return
            }
            if (StorageSetup.hasAllFilesAccess()) {
                Log.i("OpenLegend", "permission granted detected; bringing LauncherActivity forward")
                stopPermissionWatch()
                bringSelfToFront()
                return
            }
            val elapsed = System.currentTimeMillis() - permissionPollStartMs
            if (elapsed >= PERMISSION_POLL_TIMEOUT_MS) {
                stopPermissionWatch()
                return
            }
            mainHandler.postDelayed(this, PERMISSION_POLL_INTERVAL_MS)
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        evaluateAndShow()
    }

    override fun onNewIntent(intent: Intent?) {
        super.onNewIntent(intent)
        setIntent(intent)
        if (awaitingPermissionReturn) {
            handleReturnFromPermissionSettings()
        } else if (!activeCopyBusy && !launchedGame) {
            evaluateAndShow()
        }
    }

    override fun onResume() {
        super.onResume()
        if (launchedGame) return
        if (awaitingPermissionReturn) {
            handleReturnFromPermissionSettings()
            return
        }
        if (currentScreen is ScreenState.Permission && StorageSetup.hasStoragePermission(this)) {
            evaluateAndShow()
        }
    }

    override fun onDestroy() {
        stopPermissionWatch()
        copyCancelled.set(true)
        ioExecutor.shutdownNow()
        super.onDestroy()
    }

    @Deprecated("Deprecated in Java")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode == REQUEST_OPEN_TREE) {
            if (resultCode != RESULT_OK) {
                return
            }
            val uri = data?.data ?: return
            val screen = currentScreen
            val (target, canGoBack) = when (screen) {
                is ScreenState.SelectSourceFolder -> screen.target to screen.canGoBackToLocation
                is ScreenState.MissingRequiredFiles -> screen.target to screen.canGoBackToLocation
                is ScreenState.MissingOptionalFiles -> screen.target to screen.canGoBackToLocation
                is ScreenState.InsufficientSpace -> screen.target to screen.canGoBackToLocation
                is ScreenState.SameAsDestination -> screen.target to screen.canGoBackToLocation
                is ScreenState.ErrorMessage -> {
                    val rt = screen.returnTarget ?: return
                    rt to screen.canGoBackToLocation
                }
                else -> return
            }
            scanSelectedFolder(uri, target, canGoBack)
        }
    }

    override fun onRequestPermissionsResult(
        requestCode: Int,
        permissions: Array<out String>,
        grantResults: IntArray,
    ) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode != REQUEST_LEGACY_STORAGE) return
        if (grantResults.isNotEmpty() && grantResults.all { it == PackageManager.PERMISSION_GRANTED }) {
            evaluateAndShow()
        } else {
            showScreen(
                ScreenState.Permission(
                    deniedReason = "尚未獲得儲存空間存取權限，無法讀取或儲存遊戲資料。請再次授權。",
                ),
            )
        }
    }

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        val code = event.keyCode
        val isBack = code == KeyEvent.KEYCODE_BACK || code == KeyEvent.KEYCODE_BUTTON_B
        if (isBack && (event.flags and KeyEvent.FLAG_FALLBACK) == 0) {
            if (event.action == KeyEvent.ACTION_DOWN) {
                if (event.repeatCount == 0) {
                    pendingBackConsumeUp = true
                    handleBackNavigation()
                }
                return true
            }
            if (event.action == KeyEvent.ACTION_UP && pendingBackConsumeUp) {
                pendingBackConsumeUp = false
                return true
            }
        }
        return super.dispatchKeyEvent(event)
    }

    private fun handleBackNavigation() {
        when (val screen = currentScreen) {
            is ScreenState.ConfirmSwitchToInternal -> {
                showScreen(ScreenState.MissingSdCard(screen.savedSdPath))
            }
            is ScreenState.MissingRequiredFiles -> {
                showScreen(ScreenState.SelectSourceFolder(screen.target, screen.canGoBackToLocation))
            }
            is ScreenState.MissingOptionalFiles -> {
                showScreen(ScreenState.SelectSourceFolder(screen.target, screen.canGoBackToLocation))
            }
            is ScreenState.InsufficientSpace -> {
                if (screen.canGoBackToLocation && lastLocationCandidates.size >= 2) {
                    showScreen(ScreenState.ChooseNewLocation(lastLocationCandidates))
                } else {
                    showScreen(ScreenState.SelectSourceFolder(screen.target, screen.canGoBackToLocation))
                }
            }
            is ScreenState.SameAsDestination -> {
                showScreen(ScreenState.SelectSourceFolder(screen.target, screen.canGoBackToLocation))
            }
            is ScreenState.ErrorMessage -> {
                if (screen.returnTarget != null) {
                    showScreen(
                        ScreenState.SelectSourceFolder(
                            screen.returnTarget,
                            screen.canGoBackToLocation,
                        ),
                    )
                } else {
                    evaluateAndShow()
                }
            }
            is ScreenState.Copying -> {
                copyCancelled.set(true)
                showScreen(ScreenState.SelectSourceFolder(screen.target, screen.canGoBackToLocation))
            }
            is ScreenState.SelectSourceFolder -> {
                if (screen.canGoBackToLocation && lastLocationCandidates.size >= 2) {
                    showScreen(ScreenState.ChooseNewLocation(lastLocationCandidates))
                } else {
                    finish()
                }
            }
            is ScreenState.Scanning -> {
                // Wait for quick scan to finish.
            }
            is ScreenState.Permission,
            is ScreenState.MissingSdCard,
            is ScreenState.ChooseExistingData,
            is ScreenState.ChooseNewLocation,
            -> {
                finish()
            }
        }
    }

    private fun handleReturnFromPermissionSettings() {
        stopPermissionWatch()
        if (StorageSetup.hasStoragePermission(this)) {
            evaluateAndShow()
        } else {
            showScreen(
                ScreenState.Permission(
                    deniedReason = "尚未開啟「所有檔案存取權」，無法讀取遊戲檔案及存檔。請點擊下方按鈕重新授權。",
                ),
            )
        }
    }

    private fun evaluateAndShow() {
        if (launchedGame || activeCopyBusy) return
        if (!StorageSetup.hasStoragePermission(this)) {
            showScreen(ScreenState.Permission())
            return
        }

        when (val decision = StorageSetup.evaluateStartupDecision(this)) {
            is StartupDecision.LaunchGame -> {
                launchGame(File(decision.rootPath), decision.kind)
            }
            is StartupDecision.MissingSdCard -> {
                showScreen(ScreenState.MissingSdCard(decision.savedPath))
            }
            is StartupDecision.ChooseExistingData -> {
                showScreen(ScreenState.ChooseExistingData(decision.candidates))
            }
            is StartupDecision.ChooseNewLocation -> {
                lastLocationCandidates = decision.candidates
                showScreen(ScreenState.ChooseNewLocation(decision.candidates))
            }
            is StartupDecision.SelectSourceFolder -> {
                lastLocationCandidates = emptyList()
                showScreen(
                    ScreenState.SelectSourceFolder(
                        target = decision.target,
                        canGoBackToLocation = false,
                    ),
                )
            }
        }
    }

    private fun launchGame(root: File, kind: StorageKind) {
        val bootstrapResult = StorageSetup.bootstrapRootFiles(this, root)
        if (bootstrapResult.isFailure) {
            showScreen(
                ScreenState.ErrorMessage(
                    title = "無法建立遊戲資料夾",
                    detail = bootstrapResult.exceptionOrNull()?.message ?: "請檢查儲存空間權限及剩餘容量。",
                ),
            )
            return
        }
        StorageSetup.savePreferredLocation(this, root, kind)
        launchedGame = true
        val intent = Intent(this, OpenLegendActivity::class.java).apply {
            putExtra(StorageSetup.EXTRA_ROOT_DIR, root.absolutePath)
        }
        startActivity(intent)
        finish()
    }

    private fun requestStoragePermission() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            awaitingPermissionReturn = true
            permissionPollStartMs = System.currentTimeMillis()
            stopPermissionWatch(keepAwaiting = true)
            mainHandler.postDelayed(permissionPollRunnable, PERMISSION_POLL_INTERVAL_MS)

            // Launch without FLAG_ACTIVITY_NEW_TASK so Settings stays in our task stack,
            // enabling compliant auto-return when permission turns true.
            val appSettingsIntent = Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION).apply {
                data = Uri.parse("package:$packageName")
            }
            val started = runCatching {
                startActivity(appSettingsIntent)
            }.isSuccess
            if (!started) {
                runCatching {
                    startActivity(Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION))
                }.onFailure {
                    stopPermissionWatch()
                    showScreen(
                        ScreenState.Permission(
                            deniedReason = "無法開啟系統授權頁面，請手動前往系統設定開啟「所有檔案存取權」。",
                        ),
                    )
                }
            }
        } else {
            val readDenied = checkSelfPermission(Manifest.permission.READ_EXTERNAL_STORAGE) !=
                PackageManager.PERMISSION_GRANTED
            val writeDenied = checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE) !=
                PackageManager.PERMISSION_GRANTED
            val shouldShow = shouldShowRequestPermissionRationale(Manifest.permission.READ_EXTERNAL_STORAGE) ||
                shouldShowRequestPermissionRationale(Manifest.permission.WRITE_EXTERNAL_STORAGE)
            val alreadyDeniedOnce = currentScreen.let { it is ScreenState.Permission && it.deniedReason != null }
            if (alreadyDeniedOnce && !shouldShow && (readDenied || writeDenied)) {
                val intent = Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS).apply {
                    data = Uri.parse("package:$packageName")
                }
                awaitingPermissionReturn = true
                startActivity(intent)
            } else {
                requestPermissions(
                    arrayOf(
                        Manifest.permission.READ_EXTERNAL_STORAGE,
                        Manifest.permission.WRITE_EXTERNAL_STORAGE,
                    ),
                    REQUEST_LEGACY_STORAGE,
                )
            }
        }
    }

    private fun stopPermissionWatch(keepAwaiting: Boolean = false) {
        mainHandler.removeCallbacks(permissionPollRunnable)
        if (!keepAwaiting) {
            awaitingPermissionReturn = false
        }
    }

    private fun bringSelfToFront() {
        val intent = Intent(this, LauncherActivity::class.java).apply {
            addFlags(
                Intent.FLAG_ACTIVITY_CLEAR_TOP or
                    Intent.FLAG_ACTIVITY_SINGLE_TOP or
                    Intent.FLAG_ACTIVITY_REORDER_TO_FRONT,
            )
        }
        runCatching { startActivity(intent) }
    }

    private fun openFolderPicker() {
        val intent = Intent(Intent.ACTION_OPEN_DOCUMENT_TREE).apply {
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
        }
        runCatching {
            startActivityForResult(intent, REQUEST_OPEN_TREE)
        }.onFailure { err ->
            showScreen(
                ScreenState.ErrorMessage(
                    title = "無法開啟資料夾選擇器",
                    detail = err.message ?: "系統未提供資料夾選擇器。",
                ),
            )
        }
    }

    private fun scanSelectedFolder(
        treeUri: Uri,
        target: StorageCandidate,
        canGoBackToLocation: Boolean,
    ) {
        showScreen(ScreenState.Scanning(target, canGoBackToLocation))
        ioExecutor.execute {
            val scanResult = StorageSetup.scanDocumentTree(this, treeUri)
            runOnUiThread {
                if (isFinishing || isDestroyed) return@runOnUiThread
                if (scanResult.isFailure) {
                    showScreen(
                        ScreenState.ErrorMessage(
                            title = "無法檢查所選資料夾",
                            detail = scanResult.exceptionOrNull()?.message ?: "請重新選擇包含 Z.COM 及 Z.DAT 的資料夾。",
                            returnTarget = target,
                            canGoBackToLocation = canGoBackToLocation,
                        ),
                    )
                    return@runOnUiThread
                }

                val scan = scanResult.getOrThrow()
                val targetRoot = File(target.rootPath)
                val targetDataDir = File(targetRoot, SafeDataCopier.DATA_DIR_NAME)

                // Check source == destination BEFORE copying or checking space.
                if (StoragePolicy.isSameDirectoryPath(scan.resolvedPath, targetDataDir.absolutePath)) {
                    showScreen(
                        ScreenState.SameAsDestination(
                            target = target,
                            canGoBackToLocation = canGoBackToLocation,
                            targetIsComplete = StorageSetup.hasCompleteGameData(targetRoot),
                        ),
                    )
                    return@runOnUiThread
                }

                // Missing required files -> refuse to copy and list exact filenames.
                if (!scan.audit.hasAllRequired) {
                    showScreen(
                        ScreenState.MissingRequiredFiles(
                            target = target,
                            canGoBackToLocation = canGoBackToLocation,
                            missingRequired = scan.audit.missingRequired,
                            sourceLabel = scan.sourceLabel,
                        ),
                    )
                    return@runOnUiThread
                }

                // Space check before starting copy.
                val availableBytes = StorageSetup.availableBytesFor(targetRoot)
                val requiredBytes = StoragePolicy.requiredBytesWithMargin(scan.audit.totalCopyBytes)
                if (availableBytes < requiredBytes) {
                    showScreen(
                        ScreenState.InsufficientSpace(
                            target = target,
                            canGoBackToLocation = canGoBackToLocation,
                            requiredBytes = requiredBytes,
                            availableBytes = availableBytes,
                        ),
                    )
                    return@runOnUiThread
                }

                // Missing only optional music/SFX -> inform user and let them decide.
                if (scan.audit.hasMissingOptional) {
                    showScreen(
                        ScreenState.MissingOptionalFiles(
                            target = target,
                            canGoBackToLocation = canGoBackToLocation,
                            scan = scan,
                        ),
                    )
                    return@runOnUiThread
                }

                startSafeCopy(target, canGoBackToLocation, scan)
            }
        }
    }

    private fun startSafeCopy(
        target: StorageCandidate,
        canGoBackToLocation: Boolean,
        scan: DocumentTreeScanResult,
    ) {
        val files = scan.audit.matchedFiles
        val totalBytes = files.sumOf { it.source.sizeBytes.coerceAtLeast(0L) }
        copyCancelled = AtomicBoolean(false)
        activeCopyBusy = true
        showScreen(
            ScreenState.Copying(
                target = target,
                canGoBackToLocation = canGoBackToLocation,
                copiedCount = 0,
                totalCount = files.size,
                currentName = "準備中",
                copiedBytes = 0L,
                totalBytes = totalBytes,
            ),
        )

        val targetRoot = File(target.rootPath)
        val cancelFlag = copyCancelled
        ioExecutor.execute {
            val outcome = SafeDataCopier.copyToDataSafely(
                targetRoot = targetRoot,
                sourceResolvedPath = scan.resolvedPath,
                filesToCopy = files,
                openStream = { source ->
                    val uri = Uri.parse(source.id)
                    contentResolver.openInputStream(uri)
                        ?: throw IOException("無法讀取檔案：${source.name}")
                },
                isCancelled = { cancelFlag.get() },
                onProgress = { copiedCount, totalCount, fileName, copiedBytes, estTotal ->
                    runOnUiThread {
                        if (!activeCopyBusy || isFinishing || isDestroyed) return@runOnUiThread
                        updateCopyProgressUi(copiedCount, totalCount, fileName, copiedBytes, estTotal)
                    }
                },
            )

            runOnUiThread {
                activeCopyBusy = false
                if (isFinishing || isDestroyed) return@runOnUiThread
                when (outcome) {
                    is CopyOutcome.Success -> {
                        launchGame(targetRoot, target.kind)
                    }
                    is CopyOutcome.SameAsDestination -> {
                        showScreen(
                            ScreenState.SameAsDestination(
                                target = target,
                                canGoBackToLocation = canGoBackToLocation,
                                targetIsComplete = StorageSetup.hasCompleteGameData(targetRoot),
                            ),
                        )
                    }
                    is CopyOutcome.Cancelled -> {
                        showScreen(ScreenState.SelectSourceFolder(target, canGoBackToLocation))
                    }
                    is CopyOutcome.Failed -> {
                        showScreen(
                            ScreenState.ErrorMessage(
                                title = "複製遊戲檔案失敗",
                                detail = "${outcome.message}\n\n原有資料及存檔未被覆蓋，可重新選擇資料夾再試。",
                                returnTarget = target,
                                canGoBackToLocation = canGoBackToLocation,
                            ),
                        )
                    }
                }
            }
        }
    }

    private fun updateCopyProgressUi(
        copiedCount: Int,
        totalCount: Int,
        fileName: String,
        copiedBytes: Long,
        totalBytes: Long,
    ) {
        val percent = if (totalCount > 0) (copiedCount * 100) / totalCount else 0
        copyProgressBar?.max = totalCount.coerceAtLeast(1)
        copyProgressBar?.progress = copiedCount
        copyStatusText?.text = "正在複製遊戲檔案（$percent%）：$copiedCount / $totalCount"
        copyDetailText?.text = if (totalBytes > 0L) {
            "目前檔案：$fileName　（${formatSize(copiedBytes)} / ${formatSize(totalBytes)}）"
        } else {
            "目前檔案：$fileName"
        }
    }

    private fun showScreen(state: ScreenState) {
        currentScreen = state
        copyProgressBar = null
        copyStatusText = null
        copyDetailText = null

        val root = ScrollView(this).apply {
            setBackgroundColor(Color.parseColor("#11161D"))
            isFillViewport = true
        }
        val card = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(dp(36), dp(22), dp(36), dp(22))
            layoutParams = ViewGroup.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT,
            )
        }
        root.addView(card)

        var initialFocus: View? = null

        when (state) {
            is ScreenState.Permission -> {
                card.addView(makeTitle("OpenLegend — 儲存空間授權"))
                val bodyText = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                    "本應用程式需要「所有檔案存取權」，才能在機內儲存空間或記憶卡讀取遊戲檔案、寫入存檔及設定。\n授權完成後將自動返回本應用程式。"
                } else {
                    "本應用程式需要儲存空間讀寫權限，才能在機內儲存空間讀取遊戲檔案、寫入存檔及設定。（Android 8 至 10 僅支援機內儲存空間。）"
                }
                card.addView(makePanelText(bodyText))
                if (state.deniedReason != null) {
                    card.addView(makeNoticeText(state.deniedReason, "#F0A090"))
                }
                val btnRow = makeButtonRow()
                val btnGrant = makeButton("前往授權") { requestStoragePermission() }
                btnRow.addView(btnGrant, makeButtonParams(isLast = true))
                card.addView(btnRow)
                initialFocus = btnGrant
            }

            is ScreenState.MissingSdCard -> {
                card.addView(makeTitle("找不到記憶卡"))
                card.addView(
                    makePanelText(
                        "找不到記憶卡，請插入後重試。\n\n為保障原有進度，本應用程式不會自動切換至機內儲存空間，亦不會建立空白存檔。",
                    ),
                )
                val btnRow = makeButtonRow()
                val btnRetry = makeButton("重試") { evaluateAndShow() }
                val btnSwitch = makeButton("改用機內儲存空間") {
                    showScreen(ScreenState.ConfirmSwitchToInternal(state.savedPath))
                }
                btnRow.addView(btnRetry, makeButtonParams(isLast = false))
                btnRow.addView(btnSwitch, makeButtonParams(isLast = true))
                card.addView(btnRow)
                initialFocus = btnRetry
            }

            is ScreenState.ConfirmSwitchToInternal -> {
                card.addView(makeTitle("確認改用機內儲存空間"))
                card.addView(
                    makePanelText(
                        "機內儲存空間與記憶卡的存檔、設定及備份完全分開保存，改用機內後不會自動轉移記憶卡上的存檔。\n\n如機內儲存空間已有遊戲資料，將會直接讀取機內資料；如沒有，將需重新選擇原版遊戲資料夾複製。",
                    ),
                )
                val btnRow = makeButtonRow()
                val btnConfirm = makeButton("確認改用機內") {
                    val internalRoot = StorageSetup.sharedRoot()
                    StorageSetup.savePreferredLocation(this, internalRoot, StorageKind.INTERNAL)
                    evaluateAndShow()
                }
                val btnCancel = makeButton("返回") {
                    showScreen(ScreenState.MissingSdCard(state.savedSdPath))
                }
                btnRow.addView(btnConfirm, makeButtonParams(isLast = false))
                btnRow.addView(btnCancel, makeButtonParams(isLast = true))
                card.addView(btnRow)
                initialFocus = btnCancel
            }

            is ScreenState.ChooseExistingData -> {
                card.addView(makeTitle("選擇要使用的遊戲資料"))
                card.addView(
                    makePanelText("偵測到多個位置均有完整遊戲資料，請選擇要讀取的位置："),
                )
                val listCol = LinearLayout(this).apply {
                    orientation = LinearLayout.VERTICAL
                    setPadding(0, dp(10), 0, 0)
                }
                state.candidates.forEachIndexed { idx, candidate ->
                    val saveTimeText = formatSaveTime(candidate.latestSaveEpochMs)
                    val pathHint = when (candidate.kind) {
                        StorageKind.INTERNAL -> "/sdcard/${StorageSetup.DATA_FOLDER_NAME}/"
                        StorageKind.SD_CARD -> "記憶卡/${StorageSetup.DATA_FOLDER_NAME}/"
                        StorageKind.APP_PRIVATE -> "App 專用空間/${StorageSetup.DATA_FOLDER_NAME}/"
                    }
                    val btn = makeButton("${candidate.displayName}（$pathHint）\n最近存檔：$saveTimeText") {
                        launchGame(File(candidate.rootPath), candidate.kind)
                    }
                    val lp = LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT,
                    ).apply {
                        bottomMargin = dp(8)
                    }
                    listCol.addView(btn, lp)
                    if (idx == 0) initialFocus = btn
                }
                card.addView(listCol)
            }

            is ScreenState.ChooseNewLocation -> {
                card.addView(makeTitle("選擇存放位置"))
                card.addView(
                    makePanelText(
                        "請選擇遊戲檔案、存檔、設定、記錄及金手指備份的存放位置。\n複製原版遊戲資料約需 140 MB（含安全預留空間）。",
                    ),
                )
                val listCol = LinearLayout(this).apply {
                    orientation = LinearLayout.VERTICAL
                    setPadding(0, dp(12), 0, 0)
                }
                state.candidates.forEachIndexed { idx, candidate ->
                    val locationDesc = when (candidate.kind) {
                        StorageKind.INTERNAL -> "/sdcard/${StorageSetup.DATA_FOLDER_NAME}/"
                        StorageKind.SD_CARD -> "記憶卡根目錄/${StorageSetup.DATA_FOLDER_NAME}/"
                        StorageKind.APP_PRIVATE -> "App 專用空間"
                    }
                    val freeText = formatSize(candidate.availableBytes)
                    val btn = makeButton("${candidate.displayName}\n路徑：$locationDesc　｜　剩餘空間：$freeText") {
                        showScreen(
                            ScreenState.SelectSourceFolder(
                                target = candidate,
                                canGoBackToLocation = true,
                            ),
                        )
                    }
                    val lp = LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT,
                    ).apply {
                        bottomMargin = dp(10)
                    }
                    listCol.addView(btn, lp)
                    if (idx == 0) initialFocus = btn
                }
                card.addView(listCol)
            }

            is ScreenState.SelectSourceFolder -> {
                card.addView(makeTitle("選擇原版遊戲資料夾"))
                val targetDesc = if (state.target.kind == StorageKind.SD_CARD) {
                    "記憶卡（${StorageSetup.DATA_FOLDER_NAME}/）"
                } else {
                    "機內儲存空間（/sdcard/${StorageSetup.DATA_FOLDER_NAME}/）"
                }
                card.addView(
                    makePanelText(
                        "存放位置：$targetDesc　｜　剩餘空間：${formatSize(state.target.availableBytes)}\n\n" +
                            "請按下方按鈕開啟系統資料夾選擇器，並選擇包含 Z.COM 及 Z.DAT 的原版遊戲資料夾。\n" +
                            "系統最多會在所選資料夾內自動搜尋兩層。\n" +
                            "請勿直接選擇儲存空間根目錄或 Download 資料夾本身。",
                    ),
                )
                val btnRow = makeButtonRow()
                val btnPick = makeButton("選擇原版遊戲資料夾") { openFolderPicker() }
                btnRow.addView(btnPick, makeButtonParams(isLast = !state.canGoBackToLocation))
                if (state.canGoBackToLocation) {
                    val btnBack = makeButton("返回") { handleBackNavigation() }
                    btnRow.addView(btnBack, makeButtonParams(isLast = true))
                }
                card.addView(btnRow)
                initialFocus = btnPick
            }

            is ScreenState.Scanning -> {
                card.addView(makeTitle("正在檢查遊戲資料夾"))
                card.addView(makePanelText("正在掃描所選資料夾並核對必要及選用檔案，請稍候……"))
            }

            is ScreenState.MissingRequiredFiles -> {
                card.addView(makeTitle("缺少必要遊戲檔案"))
                card.addView(
                    makeNoticeText(
                        "在「${state.sourceLabel}」內缺少 ${state.missingRequired.size} 個必要檔案，因此未開始複製。請重新選擇完整的原版遊戲資料夾。",
                        "#F0A090",
                    ),
                )
                val maxDisplay = 40
                val shown = state.missingRequired.take(maxDisplay)
                val listText = buildString {
                    append(shown.joinToString("、"))
                    if (state.missingRequired.size > maxDisplay) {
                        append("\n……其餘 ${state.missingRequired.size - maxDisplay} 個檔案從略")
                    }
                }
                card.addView(makeScrollableListBox(listText))
                val btnRow = makeButtonRow()
                val btnRepick = makeButton("重新選擇資料夾") { openFolderPicker() }
                val btnBack = makeButton("返回") { handleBackNavigation() }
                btnRow.addView(btnRepick, makeButtonParams(isLast = false))
                btnRow.addView(btnBack, makeButtonParams(isLast = true))
                card.addView(btnRow)
                initialFocus = btnRepick
            }

            is ScreenState.MissingOptionalFiles -> {
                card.addView(makeTitle("缺少選用音訊檔案"))
                card.addView(
                    makeNoticeText(
                        "已找到全部必要檔案，但缺少 ${state.scan.audit.missingOptional.size} 個音樂或音效檔案。仍可正常遊玩，但部分背景音樂或音效將無法播放。",
                        "#F2D18A",
                    ),
                )
                val shown = state.scan.audit.missingOptional.take(40)
                val listText = buildString {
                    append(shown.joinToString("、"))
                    if (state.scan.audit.missingOptional.size > 40) {
                        append("\n……其餘 ${state.scan.audit.missingOptional.size - 40} 個檔案從略")
                    }
                }
                card.addView(makeScrollableListBox(listText))
                val btnRow = makeButtonRow()
                val btnContinue = makeButton("繼續複製") {
                    startSafeCopy(state.target, state.canGoBackToLocation, state.scan)
                }
                val btnBack = makeButton("返回重選") { handleBackNavigation() }
                btnRow.addView(btnContinue, makeButtonParams(isLast = false))
                btnRow.addView(btnBack, makeButtonParams(isLast = true))
                card.addView(btnRow)
                initialFocus = btnContinue
            }

            is ScreenState.InsufficientSpace -> {
                card.addView(makeTitle("儲存空間不足"))
                card.addView(
                    makePanelText(
                        "複製遊戲資料及預留存檔空間共需 ${formatSize(state.requiredBytes)}，" +
                            "但目前所選位置只餘 ${formatSize(state.availableBytes)}。\n\n" +
                            "尚未開始複製，請釋放空間或返回改選其他存放位置。",
                    ),
                )
                val btnRow = makeButtonRow()
                val btnBack = makeButton("返回") { handleBackNavigation() }
                btnRow.addView(btnBack, makeButtonParams(isLast = true))
                card.addView(btnRow)
                initialFocus = btnBack
            }

            is ScreenState.SameAsDestination -> {
                card.addView(makeTitle("來源與目的地相同"))
                val detail = if (state.targetIsComplete) {
                    "所選資料夾即為目前的遊戲資料目的地，為避免清空檔案，不會進行自我複製。\n該位置已包含完整必要檔案，可直接進入遊戲。"
                } else {
                    "所選資料夾即為目前的遊戲資料目的地，為避免清空檔案，不會進行自我複製。\n請改選另一個存放原版遊戲檔案的資料夾。"
                }
                card.addView(makePanelText(detail))
                val btnRow = makeButtonRow()
                if (state.targetIsComplete) {
                    val btnStart = makeButton("直接進入遊戲") {
                        launchGame(File(state.target.rootPath), state.target.kind)
                    }
                    val btnBack = makeButton("重新選擇") { handleBackNavigation() }
                    btnRow.addView(btnStart, makeButtonParams(isLast = false))
                    btnRow.addView(btnBack, makeButtonParams(isLast = true))
                    initialFocus = btnStart
                } else {
                    val btnRepick = makeButton("重新選擇資料夾") { openFolderPicker() }
                    val btnBack = makeButton("返回") { handleBackNavigation() }
                    btnRow.addView(btnRepick, makeButtonParams(isLast = false))
                    btnRow.addView(btnBack, makeButtonParams(isLast = true))
                    initialFocus = btnRepick
                }
                card.addView(btnRow)
            }

            is ScreenState.Copying -> {
                card.addView(makeTitle("正在準備遊戲資料"))
                val statusLabel = makePanelText("")
                val progressBar = ProgressBar(
                    this,
                    null,
                    android.R.attr.progressBarStyleHorizontal,
                ).apply {
                    isIndeterminate = false
                    max = state.totalCount.coerceAtLeast(1)
                    progress = state.copiedCount
                    progressDrawable = LayerDrawable(
                        arrayOf(
                            GradientDrawable().apply {
                                setColor(Color.parseColor("#243140"))
                                cornerRadius = dp(6).toFloat()
                            },
                            ClipDrawable(
                                GradientDrawable().apply {
                                    setColor(Color.parseColor("#E6B84C"))
                                    cornerRadius = dp(6).toFloat()
                                },
                                Gravity.START,
                                ClipDrawable.HORIZONTAL,
                            ),
                        ),
                    ).apply {
                        setId(0, android.R.id.background)
                        setId(1, android.R.id.progress)
                    }
                    layoutParams = LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT,
                        dp(18),
                    ).apply {
                        topMargin = dp(12)
                        bottomMargin = dp(10)
                    }
                }
                val detailLabel = TextView(this).apply {
                    textSize = 14f
                    setTextColor(Color.parseColor("#9EB0C5"))
                    setPadding(0, 0, 0, dp(14))
                }
                copyStatusText = statusLabel
                copyProgressBar = progressBar
                copyDetailText = detailLabel
                updateCopyProgressUi(
                    state.copiedCount,
                    state.totalCount,
                    state.currentName,
                    state.copiedBytes,
                    state.totalBytes,
                )
                card.addView(statusLabel)
                card.addView(progressBar)
                card.addView(detailLabel)
                val btnRow = makeButtonRow()
                val btnCancel = makeButton("取消複製") { handleBackNavigation() }
                btnRow.addView(btnCancel, makeButtonParams(isLast = true))
                card.addView(btnRow)
                initialFocus = btnCancel
            }

            is ScreenState.ErrorMessage -> {
                card.addView(makeTitle(state.title))
                card.addView(makeNoticeText(state.detail, "#F0A090"))
                val btnRow = makeButtonRow()
                val btnRetry = makeButton(if (state.returnTarget != null) "重新選擇資料夾" else "重試") {
                    if (state.returnTarget != null) {
                        showScreen(
                            ScreenState.SelectSourceFolder(
                                state.returnTarget,
                                state.canGoBackToLocation,
                            ),
                        )
                    } else {
                        evaluateAndShow()
                    }
                }
                btnRow.addView(btnRetry, makeButtonParams(isLast = true))
                card.addView(btnRow)
                initialFocus = btnRetry
            }
        }

        setContentView(root)
        initialFocus?.post { initialFocus.requestFocus() }
    }

    private fun makeTitle(text: String): TextView {
        return TextView(this).apply {
            this.text = text
            textSize = 24f
            typeface = Typeface.DEFAULT_BOLD
            setTextColor(Color.parseColor("#F2D18A"))
            setPadding(0, 0, 0, dp(12))
        }
    }

    private fun makePanelText(text: String): TextView {
        return TextView(this).apply {
            this.text = text
            textSize = 15f
            setTextColor(Color.parseColor("#E3EAF2"))
            setLineSpacing(dp(4).toFloat(), 1f)
            setPadding(dp(16), dp(14), dp(16), dp(14))
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#1B232E"))
                cornerRadius = dp(8).toFloat()
                setStroke(dp(1), Color.parseColor("#334154"))
            }
        }
    }

    private fun makeNoticeText(text: String, colorHex: String): TextView {
        return TextView(this).apply {
            this.text = text
            textSize = 14f
            setTextColor(Color.parseColor(colorHex))
            setLineSpacing(dp(3).toFloat(), 1f)
            setPadding(dp(4), dp(10), dp(4), dp(4))
        }
    }

    private fun makeScrollableListBox(content: String): View {
        val inner = TextView(this).apply {
            text = content
            textSize = 13f
            setTextColor(Color.parseColor("#DCE3EC"))
            setLineSpacing(dp(3).toFloat(), 1f)
            setPadding(dp(14), dp(10), dp(14), dp(10))
        }
        return ScrollView(this).apply {
            background = GradientDrawable().apply {
                setColor(Color.parseColor("#161D26"))
                cornerRadius = dp(8).toFloat()
                setStroke(dp(1), Color.parseColor("#334154"))
            }
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                dp(160),
            ).apply {
                topMargin = dp(8)
                bottomMargin = dp(4)
            }
            addView(inner)
        }
    }

    private fun makeButtonRow(): LinearLayout {
        return LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.START
            setPadding(0, dp(16), 0, 0)
        }
    }

    private fun makeButtonParams(isLast: Boolean): LinearLayout.LayoutParams {
        return LinearLayout.LayoutParams(
            0,
            ViewGroup.LayoutParams.WRAP_CONTENT,
            1f,
        ).apply {
            if (!isLast) marginEnd = dp(12)
        }
    }

    private fun makeButton(label: String, onClick: () -> Unit): Button {
        return Button(this).apply {
            text = label
            isAllCaps = false
            isFocusable = true
            isFocusableInTouchMode = false
            gravity = Gravity.CENTER
            textSize = 15f
            setLineSpacing(dp(3).toFloat(), 1f)
            setTextColor(Color.WHITE)
            setPadding(dp(14), dp(14), dp(14), dp(14))
            background = StateListDrawable().apply {
                addState(
                    intArrayOf(android.R.attr.state_focused),
                    GradientDrawable().apply {
                        setColor(Color.parseColor("#355C8A"))
                        cornerRadius = dp(8).toFloat()
                        setStroke(dp(3), Color.parseColor("#F2D18A"))
                    },
                )
                addState(
                    intArrayOf(android.R.attr.state_pressed),
                    GradientDrawable().apply {
                        setColor(Color.parseColor("#2A4B72"))
                        cornerRadius = dp(8).toFloat()
                        setStroke(dp(2), Color.parseColor("#F2D18A"))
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

    private fun formatSize(bytes: Long): String {
        val gb = bytes / (1024.0 * 1024.0 * 1024.0)
        return if (gb >= 1.0) {
            String.format(Locale.US, "%.1f GB", gb)
        } else {
            val mb = bytes / (1024.0 * 1024.0)
            String.format(Locale.US, "%.1f MB", mb)
        }
    }

    private fun formatSaveTime(epochMs: Long?): String {
        if (epochMs == null || epochMs <= 0L) {
            return "尚無存檔"
        }
        return SimpleDateFormat("yyyy-MM-dd HH:mm", Locale.US).format(Date(epochMs))
    }

    private fun dp(value: Int): Int {
        return (value * resources.displayMetrics.density).toInt()
    }
}
