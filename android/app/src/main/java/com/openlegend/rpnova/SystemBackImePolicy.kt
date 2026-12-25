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
    FORWARD_TO_IME,
    DISPATCH_TO_GAME,
    CONSUME_NOOP,
}

data class BackDispatchResult(
    val action: BackKeyAction,
    val nextForwardingToIme: Boolean,
)

object SystemBackImePolicy {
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

    fun decideBackKey(
        actionDown: Boolean,
        actionUp: Boolean,
        repeatCount: Int,
        softKeyboardVisible: Boolean,
        forwardingToIme: Boolean,
    ): BackDispatchResult {
        return when {
            actionDown && repeatCount == 0 -> {
                if (softKeyboardVisible) {
                    BackDispatchResult(BackKeyAction.FORWARD_TO_IME, true)
                } else {
                    BackDispatchResult(BackKeyAction.DISPATCH_TO_GAME, false)
                }
            }
            actionDown && repeatCount > 0 -> {
                if (forwardingToIme) {
                    BackDispatchResult(BackKeyAction.FORWARD_TO_IME, true)
                } else {
                    BackDispatchResult(BackKeyAction.CONSUME_NOOP, false)
                }
            }
            actionUp -> {
                if (forwardingToIme) {
                    BackDispatchResult(BackKeyAction.FORWARD_TO_IME, false)
                } else {
                    BackDispatchResult(BackKeyAction.CONSUME_NOOP, false)
                }
            }
            else -> {
                if (forwardingToIme) {
                    BackDispatchResult(BackKeyAction.FORWARD_TO_IME, true)
                } else {
                    BackDispatchResult(BackKeyAction.CONSUME_NOOP, false)
                }
            }
        }
    }
}
