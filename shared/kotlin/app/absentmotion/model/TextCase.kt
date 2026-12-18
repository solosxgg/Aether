package app.absentmotion.model

import app.absentmotion.R
import java.util.Locale

internal enum class TextCaseMode(val glyph: String, val labelRes: Int) {
    Original("A-", R.string.lyrics_script_original),
    Upper("AA", R.string.text_case_upper),
    Lower("aa", R.string.text_case_lower),
    Title("Aa", R.string.text_case_title),
    Sentence("Aa.", R.string.text_case_sentence),
    Toggle("aA", R.string.text_case_toggle),
}

private fun Char.isCasedLetter(): Boolean = isLetter() && (isLowerCase() || isUpperCase() || isTitleCase())

internal fun convertTextCase(text: String, mode: TextCaseMode, locale: Locale = Locale.getDefault()): String {
    if (text.isEmpty()) return text
    return when (mode) {
        TextCaseMode.Original -> text
        TextCaseMode.Upper -> buildString(text.length) {
            for (ch in text) {
                if (ch.isCasedLetter()) append(ch.toString().uppercase(locale)) else append(ch)
            }
        }
        TextCaseMode.Lower -> buildString(text.length) {
            for (ch in text) {
                if (ch.isCasedLetter()) append(ch.toString().lowercase(locale)) else append(ch)
            }
        }
        TextCaseMode.Title -> buildString(text.length) {
            var wordStart = true
            for (ch in text) {
                if (ch.isCasedLetter()) {
                    append(if (wordStart) ch.toString().uppercase(locale) else ch.toString().lowercase(locale))
                    wordStart = false
                } else {
                    append(ch)
                    if (ch.isWhitespace() || ch in "-_—–/([{\"'“‘") wordStart = true
                    else if (ch.isDigit() || ch.isLetter()) wordStart = false
                }
            }
        }
        TextCaseMode.Sentence -> buildString(text.length) {
            var sentenceStart = true
            for (ch in text) {
                if (ch.isCasedLetter()) {
                    append(if (sentenceStart) ch.toString().uppercase(locale) else ch.toString().lowercase(locale))
                    sentenceStart = false
                } else {
                    append(ch)
                    if (ch == '.' || ch == '!' || ch == '?' || ch == '\n' || ch == '\r') sentenceStart = true
                    else if (ch.isDigit() || ch.isLetter()) sentenceStart = false
                }
            }
        }
        TextCaseMode.Toggle -> buildString(text.length) {
            for (ch in text) {
                when {
                    !ch.isCasedLetter() -> append(ch)
                    ch.isUpperCase() || ch.isTitleCase() -> append(ch.toString().lowercase(locale))
                    else -> append(ch.toString().uppercase(locale))
                }
            }
        }
    }
}
