package com.openlegend.rpnova

data class SoftKeyboardSnapshot(
    val imeInsetsVisible: Boolean?,
    val textEditVisible: Boolean,
    val textEditWidth: Int,
    val textEditHeight: Int,
    val textEditHasFocus: Boolean,
    val immAcceptingText: Boolean,
    val rootHeightPx: Int,
    val visibleFrameBottomPx: Int,
)

enum class BackKeyAction {
    DISMISS_IME,
    DISPATCH_TO_GAME,
    CONSUME_NOOP,
}

enum class ImeVisibilityEvent {
    NONE,
    SHOWN,
    HIDDEN,
}

enum class ImeLanguageKind {
    LATIN_ALPHABET,
    CJK_OR_UNKNOWN,
}

enum class ImeCompositionState(val code: Int) {
    NONE(0),
    LATIN_COMPOSING(1),
    BLOCKING_COMPOSING(2),
}

enum class PreImeBackAction {
    PASS_THROUGH,
    DISMISS_IME,
    CONSUME_NOOP,
}

data class PreImeBackResult(
    val action: PreImeBackAction,
    val nextDismissingIme: Boolean,
)

data class BackDispatchResult(
    val action: BackKeyAction,
    val nextDismissingIme: Boolean,
)

class ImeVisibilityTracker {
    var visible: Boolean = false
        private set
    private var suppressShownUntilHidden: Boolean = false

    @Synchronized
    fun onObservedVisibility(nowVisible: Boolean): ImeVisibilityEvent {
        if (suppressShownUntilHidden) {
            if (!nowVisible) {
                suppressShownUntilHidden = false
                visible = false
            }
            return ImeVisibilityEvent.NONE
        }
        if (!visible && nowVisible) {
            visible = true
            return ImeVisibilityEvent.SHOWN
        }
        if (visible && !nowVisible) {
            visible = false
            return ImeVisibilityEvent.HIDDEN
        }
        return ImeVisibilityEvent.NONE
    }

    @Synchronized
    fun onDismissRequestedByBack(): ImeVisibilityEvent {
        suppressShownUntilHidden = true
        visible = false
        return ImeVisibilityEvent.HIDDEN
    }

    @Synchronized
    fun onDismissRequestedByNative(): ImeVisibilityEvent {
        suppressShownUntilHidden = true
        visible = false
        return ImeVisibilityEvent.NONE
    }

    @Synchronized
    fun onReopenRequestedByNative() {
        suppressShownUntilHidden = false
    }

    @Synchronized
    fun onPause() {
        visible = false
        suppressShownUntilHidden = false
    }
}

object SystemBackImePolicy {
    const val ANDROID_INPUT_TYPE_CLASS_TEXT = 0x00000001
    const val ANDROID_INPUT_TYPE_TEXT_VARIATION_NORMAL = 0x00000000
    const val ANDROID_INPUT_TYPE_TEXT_FLAG_CAP_SENTENCES = 0x00004000
    const val ANDROID_INPUT_TYPE_TEXT_FLAG_AUTO_CORRECT = 0x00008000
    const val ANDROID_INPUT_TYPE_TEXT_FLAG_AUTO_COMPLETE = 0x00010000
    const val ANDROID_INPUT_TYPE_TEXT_FLAG_MULTI_LINE = 0x00020000
    const val ANDROID_INPUT_TYPE_TEXT_FLAG_NO_SUGGESTIONS = 0x00080000
    const val SDL_DEFAULT_ANDROID_INPUT_TYPE =
        ANDROID_INPUT_TYPE_CLASS_TEXT or
            ANDROID_INPUT_TYPE_TEXT_VARIATION_NORMAL or
            ANDROID_INPUT_TYPE_TEXT_FLAG_CAP_SENTENCES or
            ANDROID_INPUT_TYPE_TEXT_FLAG_AUTO_CORRECT or
            ANDROID_INPUT_TYPE_TEXT_FLAG_AUTO_COMPLETE or
            ANDROID_INPUT_TYPE_TEXT_FLAG_MULTI_LINE

    fun buildNameEntryInputType(sdlDefault: Int = SDL_DEFAULT_ANDROID_INPUT_TYPE): Int {
        return (sdlDefault and
            (ANDROID_INPUT_TYPE_TEXT_FLAG_AUTO_CORRECT or
                ANDROID_INPUT_TYPE_TEXT_FLAG_AUTO_COMPLETE).inv()) or
            ANDROID_INPUT_TYPE_TEXT_FLAG_NO_SUGGESTIONS
    }

    fun classifyImeLanguage(languageTag: String?, locale: String?): ImeLanguageKind {
        val raw = languageTag?.takeIf { it.isNotBlank() } ?: locale?.takeIf { it.isNotBlank() }
            ?: return ImeLanguageKind.CJK_OR_UNKNOWN
        val primary = raw.trim().lowercase().replace('_', '-').substringBefore('-')
        return if (primary == "en" || primary == "zz") {
            ImeLanguageKind.LATIN_ALPHABET
        } else {
            ImeLanguageKind.CJK_OR_UNKNOWN
        }
    }

    fun classifyImeComposition(
        composingStart: Int,
        composingEnd: Int,
        languageTag: String?,
        locale: String?,
    ): ImeCompositionState {
        if (!isComposingSpanActive(composingStart, composingEnd)) {
            return ImeCompositionState.NONE
        }
        return if (classifyImeLanguage(languageTag, locale) == ImeLanguageKind.LATIN_ALPHABET) {
            ImeCompositionState.LATIN_COMPOSING
        } else {
            ImeCompositionState.BLOCKING_COMPOSING
        }
    }

    fun shouldBlockStartConfirm(state: ImeCompositionState): Boolean {
        return state == ImeCompositionState.BLOCKING_COMPOSING
    }

    fun shouldBlockGamepadBackspace(state: ImeCompositionState): Boolean {
        return state == ImeCompositionState.BLOCKING_COMPOSING
    }

    fun shouldFinishComposingOnGamepadBackspace(state: ImeCompositionState): Boolean {
        return state == ImeCompositionState.LATIN_COMPOSING
    }

    fun isSoftKeyboardVisible(snapshot: SoftKeyboardSnapshot): Boolean {
        // API 30+ WindowInsets.Type.ime() is authoritative when attached.
        if (snapshot.imeInsetsVisible != null) {
            return snapshot.imeInsetsVisible
        }
        // Fallback for API 26-29 or unattached rootWindowInsets:
        // 1) Docked soft keyboard occluding the bottom of the window.
        if (snapshot.rootHeightPx > 0 && snapshot.visibleFrameBottomPx in 1..snapshot.rootHeightPx) {
            val occludedHeight = snapshot.rootHeightPx - snapshot.visibleFrameBottomPx
            val threshold = maxOf(100, (snapshot.rootHeightPx * 15) / 100)
            if (occludedHeight >= threshold) {
                return true
            }
        }
        // 2) Floating/non-occluding soft keyboard: SDL COMMAND_TEXTEDIT_HIDE sets
        // layoutParams to 0x0 and clears focus while leaving visibility VISIBLE.
        return snapshot.textEditVisible &&
            snapshot.textEditWidth > 0 &&
            snapshot.textEditHeight > 0 &&
            snapshot.textEditHasFocus &&
            snapshot.immAcceptingText
    }

    fun isComposingSpanActive(composingStart: Int, composingEnd: Int): Boolean {
        return composingStart >= 0 && composingEnd >= 0 && composingStart != composingEnd
    }

    fun decidePreImeBackKey(
        actionDown: Boolean,
        actionUp: Boolean,
        repeatCount: Int,
        softKeyboardVisible: Boolean,
        dismissingIme: Boolean,
        isFallback: Boolean = false,
    ): PreImeBackResult {
        if (isFallback) {
            return PreImeBackResult(PreImeBackAction.CONSUME_NOOP, dismissingIme)
        }
        return when {
            actionDown && repeatCount == 0 -> {
                when {
                    softKeyboardVisible -> PreImeBackResult(PreImeBackAction.DISMISS_IME, true)
                    dismissingIme -> PreImeBackResult(PreImeBackAction.CONSUME_NOOP, true)
                    else -> PreImeBackResult(PreImeBackAction.PASS_THROUGH, false)
                }
            }
            actionDown && repeatCount > 0 -> {
                if (dismissingIme || softKeyboardVisible) {
                    PreImeBackResult(PreImeBackAction.CONSUME_NOOP, dismissingIme)
                } else {
                    PreImeBackResult(PreImeBackAction.PASS_THROUGH, false)
                }
            }
            actionUp -> {
                if (dismissingIme) {
                    PreImeBackResult(PreImeBackAction.CONSUME_NOOP, false)
                } else {
                    PreImeBackResult(PreImeBackAction.PASS_THROUGH, false)
                }
            }
            else -> {
                PreImeBackResult(PreImeBackAction.CONSUME_NOOP, dismissingIme)
            }
        }
    }

    fun decideBackKey(
        actionDown: Boolean,
        actionUp: Boolean,
        repeatCount: Int,
        softKeyboardVisible: Boolean,
        dismissingIme: Boolean,
        isFallback: Boolean = false,
    ): BackDispatchResult {
        if (isFallback) {
            return BackDispatchResult(BackKeyAction.CONSUME_NOOP, dismissingIme)
        }
        return when {
            actionDown && repeatCount == 0 -> {
                if (softKeyboardVisible) {
                    BackDispatchResult(BackKeyAction.DISMISS_IME, true)
                } else {
                    BackDispatchResult(BackKeyAction.DISPATCH_TO_GAME, false)
                }
            }
            actionDown && repeatCount > 0 -> {
                BackDispatchResult(BackKeyAction.CONSUME_NOOP, dismissingIme)
            }
            actionUp -> {
                BackDispatchResult(BackKeyAction.CONSUME_NOOP, false)
            }
            else -> {
                BackDispatchResult(BackKeyAction.CONSUME_NOOP, dismissingIme)
            }
        }
    }
}
