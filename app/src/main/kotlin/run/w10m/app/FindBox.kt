package run.w10m.app

import android.annotation.SuppressLint
import android.content.Context
import android.content.res.ColorStateList
import android.graphics.Color
import android.graphics.drawable.GradientDrawable
import android.os.Build
import android.text.Editable
import android.text.InputType
import android.text.TextWatcher
import android.util.TypedValue
import android.view.Gravity
import android.view.KeyEvent
import android.view.ViewGroup.LayoutParams.MATCH_PARENT
import android.view.inputmethod.EditorInfo
import android.view.inputmethod.InputMethodManager
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.ImageView

/** "Find a setting": the box of Windows' settings, and of lists that are as long. [changed] hears every letter, [asked] when Enter is pressed. */
@SuppressLint("ViewConstructor")
class FindBox(context: Context, private val look: Look, hint: Int, changed: (String) -> Unit, asked: (String) -> Unit) : FrameLayout(context) {
    private val keyboard = context.getSystemService(InputMethodManager::class.java)

    private val input = EditText(context).apply {
        val like = look.text()
        setHint(hint)
        setHintTextColor(0xFF999999.toInt())
        setTextColor(Color.BLACK)
        setTextSize(TypedValue.COMPLEX_UNIT_PX, like.textSize)
        typeface = like.typeface
        includeFontPadding = false
        gravity = Gravity.CENTER_VERTICAL
        highlightColor = look.colors.accent and 0xFFFFFF or 0x66000000
        if (Build.VERSION.SDK_INT >= 29) setTextCursorDrawable(GradientDrawable().apply {
            setColor(Color.BLACK)
            setSize(look.epx(1), 0)
        })
        inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
        // Lying on its side the phone would show nothing else than the text.
        imeOptions = EditorInfo.IME_ACTION_SEARCH or EditorInfo.IME_FLAG_NO_FULLSCREEN
        background = GradientDrawable().apply {
            setColor(Color.WHITE)
            setStroke(look.epx(2), look.colors.accent)
        }
        setPadding(look.epx(12), 0, look.epx(36), 0)
        setOnEditorActionListener { _, _, key ->
            if (key == null || key.action == KeyEvent.ACTION_DOWN) {
                leave()
                if (words.isNotBlank()) asked(words)
            }
            true
        }
    }

    private val sign = ImageView(context).apply {
        imageTintList = ColorStateList.valueOf(0xFF666666.toInt())
        setOnClickListener { if (words.isEmpty()) write() else clear() }
    }

    var words: String
        get() = input.text.toString()
        set(to) {
            input.setText(to)
            input.setSelection(to.length)
        }

    init {
        // Something else than the text has to be able to take the focus from it.
        isFocusableInTouchMode = true
        addView(input, LayoutParams(MATCH_PARENT, look.epx(32)))
        addView(sign, LayoutParams(look.epx(32), look.epx(32), Gravity.END))
        show()
        input.addTextChangedListener(object : TextWatcher {
            override fun beforeTextChanged(s: CharSequence?, start: Int, count: Int, after: Int) = Unit
            override fun onTextChanged(s: CharSequence?, start: Int, before: Int, count: Int) = Unit
            override fun afterTextChanged(s: Editable) {
                show()
                changed(s.toString())
            }
        })
    }

    private fun show() {
        val empty = words.isEmpty()
        val around = look.epx(if (empty) 9 else 6)
        sign.setPadding(around, around, around, around)
        sign.setImageResource(if (empty) R.drawable.ic_key_search else R.drawable.ic_close)
        sign.contentDescription = context.getString(if (empty) R.string.key_search else R.string.files_clear)
    }

    fun clear() {
        words = ""
    }

    /** One can write into it now, over what is there. */
    fun write() {
        input.requestFocus()
        input.selectAll()
        // Before the window has the focus there is no keyboard for it.
        input.post { keyboard.showSoftInput(input, 0) }
    }

    fun leave() {
        keyboard.hideSoftInputFromWindow(windowToken, 0)
        input.clearFocus()
    }
}
