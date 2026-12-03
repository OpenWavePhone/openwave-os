package com.openwave.tinh

import android.database.ContentObserver
import android.inputmethodservice.InputMethodService
import android.os.Handler
import android.os.Looper
import android.provider.Settings
import android.text.InputType
import android.view.KeyEvent
import android.view.View
import android.view.WindowInsetsController
import android.view.inputmethod.EditorInfo

class DropletService : InputMethodService(), DropletListener {
    private var keyboard: DropletView? = null
    private val observer = object : ContentObserver(Handler(Looper.getMainLooper())) {
        override fun onChange(selfChange: Boolean) = applyColour()
    }

    override fun onCreate() {
        super.onCreate()
        contentResolver.registerContentObserver(Settings.Global.getUriFor(COLOUR_SETTING), false, observer)
    }

    override fun onDestroy() {
        contentResolver.unregisterContentObserver(observer)
        keyboard?.model?.cancelAll()
        super.onDestroy()
    }

    override fun onCreateInputView(): View {
        val view = DropletView(this, this)
        keyboard = view
        applyColour()
        return view
    }

    override fun onStartInputView(info: EditorInfo, restarting: Boolean) {
        super.onStartInputView(info, restarting)
        applyColour()
        if (restarting) return
        val kind = info.inputType and InputType.TYPE_MASK_CLASS
        keyboard?.model?.reset(kind == InputType.TYPE_CLASS_NUMBER || kind == InputType.TYPE_CLASS_PHONE
            || kind == InputType.TYPE_CLASS_DATETIME)
    }

    override fun onFinishInputView(finishingInput: Boolean) {
        keyboard?.model?.cancelAll()
        super.onFinishInputView(finishingInput)
    }

    override fun onEvaluateFullscreenMode() = false

    override fun onEvaluateInputViewShown(): Boolean {
        super.onEvaluateInputViewShown()
        return true
    }

    override fun onComputeInsets(outInsets: Insets) {
        super.onComputeInsets(outInsets)
        val view = keyboard ?: return
        if (!view.isShown) return
        val location = IntArray(2)
        view.getLocationInWindow(location)
        val top = location[1] + view.headroomPixels
        outInsets.contentTopInsets = top
        outInsets.visibleTopInsets = top
        outInsets.touchableInsets = Insets.TOUCHABLE_INSETS_VISIBLE
    }

    private fun applyColour() {
        val (hue, saturation) = DropletColors.parse(Settings.Global.getString(contentResolver, COLOUR_SETTING))
        val palette = DropletColors.palette(hue, saturation)
        keyboard?.palette = palette
        window?.window?.let {
            it.navigationBarColor = palette.base
            it.isNavigationBarContrastEnforced = false
            it.insetsController?.setSystemBarsAppearance(0, WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS)
        }
    }

    override fun typed(text: String) {
        currentInputConnection?.commitText(text, 1)
    }

    override fun erase() = sendDownUpKeyEvents(KeyEvent.KEYCODE_DEL)

    override fun enter() {
        val options = currentInputEditorInfo?.imeOptions ?: 0
        val action = options and EditorInfo.IME_MASK_ACTION
        if (options and EditorInfo.IME_FLAG_NO_ENTER_ACTION == 0 && action != EditorInfo.IME_ACTION_NONE
            && action != EditorInfo.IME_ACTION_UNSPECIFIED) {
            currentInputConnection?.performEditorAction(action)
        } else {
            sendDownUpKeyEvents(KeyEvent.KEYCODE_ENTER)
        }
    }

    override fun swipedDown() = requestHideSelf(0)

    override fun changed() {}

    private companion object {
        const val COLOUR_SETTING = "openwave_keyboard_colour"
    }
}
