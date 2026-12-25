package com.openlegend.rpnova

import android.content.Context
import android.graphics.Rect
import android.os.Build
import android.os.Bundle
import android.os.Looper
import android.provider.Settings
import android.system.Os
import android.text.Selection
import android.util.Log
import android.view.KeyEvent
import android.view.View
import android.view.ViewGroup
import android.view.ViewTreeObserver
import android.view.WindowInsets
import android.view.WindowInsetsController
import android.view.WindowManager
import android.view.inputmethod.BaseInputConnection
import android.view.inputmethod.InputMethodManager
import android.widget.FrameLayout
import java.lang.reflect.Field
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicInteger
import org.libsdl.app.SDLActivity

class OpenLegendActivity : SDLActivity() {
    companion object {
        @Volatile
        private var activeInstance: OpenLegendActivity? = null

        @Volatile
        private var dummyEditIcField: Field? = null

        @Volatile
        private var dummyEditIcFieldLookedUp = false

        @Volatile
        private var sdlIcCommittedTextField: Field? = null

        @Volatile
        private var sdlIcCommittedTextFieldLookedUp = false

        @Volatile
        private var dummyEditInputTypeField: Field? = null

        @Volatile
        private var dummyEditInputTypeFieldLookedUp = false

        @JvmStatic
        fun notifySoftKeyboardReopenRequested(
            forceShow: Boolean,
            x: Int,
            y: Int,
            w: Int,
            h: Int,
        ): Boolean {
            val inputType = SystemBackImePolicy.buildNameEntryInputType()
            val meta = activeInstance?.readImeMetaSummary() ?: "ime_id=unknown"
            Log.i(
                "OpenLegend",
                "ime reopen_requested forceShow=$forceShow input_type=0x${inputType.toString(16)} $meta",
            )
            activeInstance?.onReopenSoftKeyboardRequested()
            return if (forceShow) {
                SDLActivity.showTextInput(
                    inputType,
                    x,
                    y,
                    w,
                    h,
                )
            } else {
                true
            }
        }

        @JvmStatic
        fun notifySoftKeyboardHideRequested(fallbackHide: Boolean) {
            val activity = activeInstance ?: return
            activity.onHideSoftKeyboardRequested(fallbackHide)
        }

        @JvmStatic
        fun queryImeCompositionState(): Int {
            val activity = activeInstance ?: return ImeCompositionState.NONE.code
            if (Looper.myLooper() == Looper.getMainLooper()) {
                return activity.readImeCompositionStateOnUiThread().code
            }
            val result = AtomicInteger(ImeCompositionState.NONE.code)
            val latch = CountDownLatch(1)
            activity.runOnUiThread {
                try {
                    result.set(activity.readImeCompositionStateOnUiThread().code)
                } finally {
                    latch.countDown()
                }
            }
            return try {
                if (latch.await(50L, TimeUnit.MILLISECONDS)) {
                    result.get()
                } else {
                    ImeCompositionState.BLOCKING_COMPOSING.code
                }
            } catch (_: InterruptedException) {
                Thread.currentThread().interrupt()
                ImeCompositionState.BLOCKING_COMPOSING.code
            }
        }

        @JvmStatic
        fun isImeComposing(): Boolean {
            return queryImeCompositionState() == ImeCompositionState.BLOCKING_COMPOSING.code
        }

        @JvmStatic
        fun syncCommittedNameText(text: String, finishLatinComposing: Boolean) {
            val activity = activeInstance ?: return
            activity.runOnUiThread {
                activity.syncCommittedNameTextOnUiThread(text, finishLatinComposing)
            }
        }

        private fun getDummyEditIcField(target: View): Field? {
            if (!dummyEditIcFieldLookedUp) {
                dummyEditIcField = runCatching {
                    target.javaClass.getDeclaredField("ic").apply {
                        isAccessible = true
                    }
                }.getOrNull()
                dummyEditIcFieldLookedUp = true
            }
            return dummyEditIcField
        }

        private fun getSdlIcCommittedTextField(ic: Any): Field? {
            if (!sdlIcCommittedTextFieldLookedUp) {
                sdlIcCommittedTextField = runCatching {
                    ic.javaClass.getDeclaredField("mCommittedText").apply {
                        isAccessible = true
                    }
                }.getOrNull()
                sdlIcCommittedTextFieldLookedUp = true
            }
            return sdlIcCommittedTextField
        }

        private fun getDummyEditInputTypeField(target: View): Field? {
            if (!dummyEditInputTypeFieldLookedUp) {
                dummyEditInputTypeField = runCatching {
                    target.javaClass.getDeclaredField("input_type").apply {
                        isAccessible = true
                    }
                }.getOrNull()
                dummyEditInputTypeFieldLookedUp = true
            }
            return dummyEditInputTypeField
        }
    }

    private external fun nativeOnSystemBackPressed()
    private external fun nativeOnSoftKeyboardShown()
    private external fun nativeOnSoftKeyboardHidden()
    private external fun nativeOnSoftKeyboardDismissRequested()
    private var dismissingIme = false
    private val imeTracker = ImeVisibilityTracker()
    private var globalLayoutListener: ViewTreeObserver.OnGlobalLayoutListener? = null

    private fun readSoftKeyboardSnapshot(): SoftKeyboardSnapshot {
        val decorView = window?.decorView
        val imeInsetsVisible: Boolean? =
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                decorView?.rootWindowInsets?.isVisible(WindowInsets.Type.ime())
            } else {
                null
            }
        val textEdit = SDLActivity.mTextEdit
        val textEditVisible = textEdit != null && textEdit.visibility == View.VISIBLE
        // Read layoutParams first because SDL COMMAND_TEXTEDIT_HIDE shrinks it to 0x0
        // before the next layout pass updates View.getWidth()/getHeight().
        val textEditWidth = textEdit?.layoutParams?.width ?: textEdit?.width ?: 0
        val textEditHeight = textEdit?.layoutParams?.height ?: textEdit?.height ?: 0
        val textEditHasFocus = textEdit?.hasFocus() == true
        val imm = getSystemService(Context.INPUT_METHOD_SERVICE) as? InputMethodManager
        val immAcceptingText = imm?.isAcceptingText == true
        val visibleFrame = Rect()
        val rootHeightPx = decorView?.height ?: 0
        val visibleFrameBottomPx =
            if (decorView != null && rootHeightPx > 0) {
                decorView.getWindowVisibleDisplayFrame(visibleFrame)
                visibleFrame.bottom
            } else {
                0
            }
        return SoftKeyboardSnapshot(
            imeInsetsVisible = imeInsetsVisible,
            textEditVisible = textEditVisible,
            textEditWidth = textEditWidth,
            textEditHeight = textEditHeight,
            textEditHasFocus = textEditHasFocus,
            immAcceptingText = immAcceptingText,
            rootHeightPx = rootHeightPx,
            visibleFrameBottomPx = visibleFrameBottomPx,
        )
    }

    private fun isSoftKeyboardVisible(): Boolean {
        return SystemBackImePolicy.isSoftKeyboardVisible(readSoftKeyboardSnapshot())
    }

    private fun dispatchSystemBack(): Boolean {
        return try {
            nativeOnSystemBackPressed()
            true
        } catch (_: UnsatisfiedLinkError) {
            false
        }
    }

    private fun dispatchSoftKeyboardShown() {
        try {
            nativeOnSoftKeyboardShown()
        } catch (_: UnsatisfiedLinkError) {
        }
    }

    private fun dispatchSoftKeyboardHidden() {
        try {
            nativeOnSoftKeyboardHidden()
        } catch (_: UnsatisfiedLinkError) {
        }
    }

    private fun dispatchSoftKeyboardDismissRequested() {
        try {
            nativeOnSoftKeyboardDismissRequested()
        } catch (_: UnsatisfiedLinkError) {
        }
    }

    private class PreImeInterceptLayout(
        context: Context,
        private val onPreImeKey: (KeyEvent) -> Boolean,
    ) : FrameLayout(context) {
        override fun dispatchKeyEventPreIme(event: KeyEvent): Boolean {
            if (onPreImeKey(event)) {
                return true
            }
            return super.dispatchKeyEventPreIme(event)
        }
    }

    private data class ImeSubtypeInfo(
        val imeId: String,
        val languageTag: String?,
        val locale: String?,
        val inputType: Int,
    )

    private fun readImeSubtypeInfo(): ImeSubtypeInfo {
        val imeId = runCatching {
            Settings.Secure.getString(contentResolver, Settings.Secure.DEFAULT_INPUT_METHOD)
        }.getOrNull() ?: "unknown"
        val imm = getSystemService(Context.INPUT_METHOD_SERVICE) as? InputMethodManager
        val subtype = runCatching { imm?.currentInputMethodSubtype }.getOrNull()
        val langTag = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N) {
            runCatching { subtype?.languageTag }.getOrNull()
        } else {
            null
        }
        val locale = @Suppress("DEPRECATION") runCatching { subtype?.locale }.getOrNull()
        val inputType = SDLActivity.mTextEdit?.let { view ->
            runCatching { getDummyEditInputTypeField(view)?.getInt(view) }.getOrNull()
        } ?: 0
        return ImeSubtypeInfo(imeId, langTag, locale, inputType)
    }

    private fun readImeMetaSummary(): String {
        val info = readImeSubtypeInfo()
        val lang = info.languageTag?.ifBlank { "<empty>" } ?: "<null>"
        val loc = info.locale?.ifBlank { "<empty>" } ?: "<null>"
        return "ime_id=${info.imeId} subtype_lang=$lang subtype_locale=$loc input_type=0x${info.inputType.toString(16)}"
    }

    private fun readImeCompositionStateOnUiThread(): ImeCompositionState {
        if (!isSoftKeyboardVisible()) {
            return ImeCompositionState.NONE
        }
        val textEdit = SDLActivity.mTextEdit ?: return ImeCompositionState.NONE
        val ic = runCatching { getDummyEditIcField(textEdit)?.get(textEdit) }.getOrNull()
        val baseIc = ic as? BaseInputConnection ?: return ImeCompositionState.NONE
        val editable = baseIc.editable ?: return ImeCompositionState.NONE
        val composingStart = BaseInputConnection.getComposingSpanStart(editable)
        val composingEnd = BaseInputConnection.getComposingSpanEnd(editable)
        val info = readImeSubtypeInfo()
        val state = SystemBackImePolicy.classifyImeComposition(
            composingStart,
            composingEnd,
            info.languageTag,
            info.locale,
        )
        val lang = info.languageTag?.ifBlank { "<empty>" } ?: "<null>"
        val loc = info.locale?.ifBlank { "<empty>" } ?: "<null>"
        Log.i(
            "OpenLegend",
            "ime composition_state state=$state ime_id=${info.imeId} subtype_lang=$lang subtype_locale=$loc input_type=0x${info.inputType.toString(16)}",
        )
        return state
    }

    private fun syncCommittedNameTextOnUiThread(text: String, finishLatinComposing: Boolean) {
        val textEdit = SDLActivity.mTextEdit ?: return
        val ic = runCatching { getDummyEditIcField(textEdit)?.get(textEdit) }.getOrNull()
        val baseIc = ic as? BaseInputConnection ?: return
        val editable = baseIc.editable ?: return
        val composingStart = BaseInputConnection.getComposingSpanStart(editable)
        val composingEnd = BaseInputConnection.getComposingSpanEnd(editable)
        var finishedLatin = false
        if (SystemBackImePolicy.isComposingSpanActive(composingStart, composingEnd)) {
            val info = readImeSubtypeInfo()
            val langKind = SystemBackImePolicy.classifyImeLanguage(info.languageTag, info.locale)
            if (!finishLatinComposing || langKind != ImeLanguageKind.LATIN_ALPHABET) {
                Log.i("OpenLegend", "ime sync_committed skipped reason=composing")
                return
            }
            baseIc.finishComposingText()
            finishedLatin = true
        }
        editable.replace(0, editable.length, text)
        BaseInputConnection.removeComposingSpans(editable)
        Selection.setSelection(editable, text.length)
        runCatching {
            getSdlIcCommittedTextField(baseIc)?.set(baseIc, text)
        }.onFailure { error ->
            Log.w("OpenLegend", "ime sync_committed field update failed: ${error.message}")
        }
        val imm = getSystemService(Context.INPUT_METHOD_SERVICE) as? InputMethodManager
        imm?.updateSelection(textEdit, text.length, text.length, -1, -1)
        Log.i("OpenLegend", "ime sync_committed len=${text.length} finished_latin=$finishedLatin")
    }

    private fun handlePreImeKeyEvent(event: KeyEvent): Boolean {
        if (event.keyCode != KeyEvent.KEYCODE_BACK) {
            return false
        }
        val isFallback = (event.flags and KeyEvent.FLAG_FALLBACK) != 0
        val decision = SystemBackImePolicy.decidePreImeBackKey(
            actionDown = event.action == KeyEvent.ACTION_DOWN,
            actionUp = event.action == KeyEvent.ACTION_UP,
            repeatCount = event.repeatCount,
            softKeyboardVisible = isSoftKeyboardVisible(),
            dismissingIme = dismissingIme,
            isFallback = isFallback,
        )
        dismissingIme = decision.nextDismissingIme
        return when (decision.action) {
            PreImeBackAction.DISMISS_IME -> {
                dismissSoftKeyboard("android_back_pre_ime")
                true
            }
            PreImeBackAction.CONSUME_NOOP -> true
            PreImeBackAction.PASS_THROUGH -> false
        }
    }

    private fun wrapSdlLayoutWithPreImeInterceptor() {
        val sdlLayout = SDLActivity.mLayout ?: return
        if (sdlLayout.parent is PreImeInterceptLayout) {
            return
        }
        val contentRoot = findViewById<ViewGroup>(android.R.id.content) ?: return
        val wrapper = PreImeInterceptLayout(this, ::handlePreImeKeyEvent)
        val layoutParams = sdlLayout.layoutParams
            ?: FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT,
            )
        val index = contentRoot.indexOfChild(sdlLayout)
        if (index < 0) {
            return
        }
        contentRoot.removeViewAt(index)
        wrapper.addView(
            sdlLayout,
            FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT,
            ),
        )
        contentRoot.addView(wrapper, index, layoutParams)
        Log.i("OpenLegend", "ime pre_ime_interceptor attached")
    }

    private fun onReopenSoftKeyboardRequested() {
        imeTracker.onReopenRequestedByNative()
    }

    private fun onHideSoftKeyboardRequested(fallbackHide: Boolean) {
        imeTracker.onDismissRequestedByNative()
        if (!fallbackHide) {
            return
        }
        runOnUiThread {
            Log.i("OpenLegend", "ime android_fallback_hide")
            val imm = getSystemService(Context.INPUT_METHOD_SERVICE) as? InputMethodManager
            val token = SDLActivity.mTextEdit?.windowToken ?: window?.decorView?.windowToken
            if (token != null) {
                imm?.hideSoftInputFromWindow(token, 0)
            }
        }
    }

    private fun onObservedSoftKeyboardVisibility(nowVisible: Boolean) {
        val event = imeTracker.onObservedVisibility(nowVisible)
        if (event != ImeVisibilityEvent.NONE) {
            Log.i("OpenLegend", "ime observed source=android_insets visible=$nowVisible event=$event")
        }
        when (event) {
            ImeVisibilityEvent.SHOWN -> dispatchSoftKeyboardShown()
            ImeVisibilityEvent.HIDDEN -> dispatchSoftKeyboardHidden()
            ImeVisibilityEvent.NONE -> Unit
        }
    }

    private fun dismissSoftKeyboard(source: String) {
        imeTracker.onDismissRequestedByBack()
        Log.i("OpenLegend", "ime dismiss_requested source=$source")
        dispatchSoftKeyboardDismissRequested()
    }

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        if (event.keyCode == KeyEvent.KEYCODE_BACK) {
            val isFallback = (event.flags and KeyEvent.FLAG_FALLBACK) != 0
            val decision = SystemBackImePolicy.decideBackKey(
                actionDown = event.action == KeyEvent.ACTION_DOWN,
                actionUp = event.action == KeyEvent.ACTION_UP,
                repeatCount = event.repeatCount,
                softKeyboardVisible = isSoftKeyboardVisible(),
                dismissingIme = dismissingIme,
                isFallback = isFallback,
            )
            dismissingIme = decision.nextDismissingIme
            return when (decision.action) {
                BackKeyAction.DISMISS_IME -> {
                    dismissSoftKeyboard("android_back_dispatch")
                    true
                }
                BackKeyAction.DISPATCH_TO_GAME -> {
                    dispatchSystemBack()
                    true
                }
                BackKeyAction.CONSUME_NOOP -> true
            }
        }
        return super.dispatchKeyEvent(event)
    }

    @Deprecated("Deprecated in Java")
    @Suppress("DEPRECATION")
    override fun onBackPressed() {
        if (isSoftKeyboardVisible()) {
            dismissSoftKeyboard("android_back_pressed")
            return
        }
        dispatchSystemBack()
    }

    override fun onPause() {
        dismissingIme = false
        imeTracker.onPause()
        super.onPause()
    }

    override fun onDestroy() {
        globalLayoutListener?.let { listener ->
            val observer = window?.decorView?.viewTreeObserver
            if (observer != null && observer.isAlive) {
                observer.removeOnGlobalLayoutListener(listener)
            }
        }
        globalLayoutListener = null
        if (activeInstance === this) {
            activeInstance = null
        }
        super.onDestroy()
    }

    override fun getLibraries(): Array<String> {
        return arrayOf("SDL3", "openlegend")
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        val rootDir = intent.getStringExtra(StorageSetup.EXTRA_ROOT_DIR)
            ?.takeIf { it.isNotBlank() }
            ?: StorageSetup.DEFAULT_SHARED_ROOT_PATH
        Os.setenv("OPENLEGEND_ANDROID_ROOT", rootDir, true)

        val buildInfo = "${BuildConfig.GIT_COMMIT} ${BuildConfig.BUILD_TIME}"
        Log.i("OpenLegend", "APK build version=$buildInfo")
        Os.setenv("OPENLEGEND_BUILD_INFO", buildInfo, true)

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            window.attributes.layoutInDisplayCutoutMode =
                WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES
        }
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)

        super.onCreate(savedInstanceState)
        wrapSdlLayoutWithPreImeInterceptor()
        applyImmersiveFullscreen()
        activeInstance = this
        attachImeVisibilityObserver()
    }

    private fun attachImeVisibilityObserver() {
        val decorView = window?.decorView ?: return
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            decorView.setOnApplyWindowInsetsListener { view, insets ->
                onObservedSoftKeyboardVisibility(insets.isVisible(WindowInsets.Type.ime()))
                view.onApplyWindowInsets(insets)
            }
        } else {
            val listener = ViewTreeObserver.OnGlobalLayoutListener {
                onObservedSoftKeyboardVisibility(isSoftKeyboardVisible())
            }
            globalLayoutListener = listener
            decorView.viewTreeObserver.addOnGlobalLayoutListener(listener)
        }
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) {
            applyImmersiveFullscreen()
        }
    }

    private fun applyImmersiveFullscreen() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            window.setDecorFitsSystemWindows(false)
            window.insetsController?.let { controller ->
                controller.hide(WindowInsets.Type.systemBars())
                controller.systemBarsBehavior =
                    WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
            }
        } else {
            @Suppress("DEPRECATION")
            window.decorView.systemUiVisibility =
                View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY or
                    View.SYSTEM_UI_FLAG_FULLSCREEN or
                    View.SYSTEM_UI_FLAG_HIDE_NAVIGATION or
                    View.SYSTEM_UI_FLAG_LAYOUT_STABLE or
                    View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN or
                    View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
        }
    }
}
