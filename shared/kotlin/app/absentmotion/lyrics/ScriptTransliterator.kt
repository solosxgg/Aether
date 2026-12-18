package app.absentmotion.lyrics

import app.absentmotion.R

internal enum class LyricScript(val labelRes: Int) {
    Original(R.string.lyrics_script_original),
    Roman(R.string.lyrics_script_roman),
    Gurmukhi(R.string.lyrics_script_gurmukhi),
    Devanagari(R.string.lyrics_script_devanagari),
}

internal object ScriptTransliterator {

    fun detectScript(text: String): LyricScript {
        var gur = 0
        var dev = 0
        var lat = 0
        for (ch in text) {
            when (ch.code) {
                in 0x0A00..0x0A7F -> gur++
                in 0x0900..0x097F -> dev++
                in 0x0041..0x005A, in 0x0061..0x007A -> lat++
            }
        }
        return when {
            gur > dev && gur >= lat -> LyricScript.Gurmukhi
            dev > gur && dev >= lat -> LyricScript.Devanagari
            lat > 0 -> LyricScript.Roman
            else -> LyricScript.Original
        }
    }

    fun convert(text: String, target: LyricScript): String {
        if (target == LyricScript.Original || text.isBlank()) return text
        val source = detectScript(text)
        if (source == target) return text
        return when (target) {
            LyricScript.Original -> text
            LyricScript.Roman -> when (source) {
                LyricScript.Gurmukhi -> gurmukhiToRoman(text)
                LyricScript.Devanagari -> devanagariToRoman(text)
                else -> text
            }
            LyricScript.Gurmukhi -> when (source) {
                LyricScript.Roman -> romanToGurmukhi(text)
                LyricScript.Devanagari -> romanToGurmukhi(devanagariToRoman(text))
                else -> text
            }
            LyricScript.Devanagari -> when (source) {
                LyricScript.Roman -> romanToDevanagari(text)
                LyricScript.Gurmukhi -> romanToDevanagari(gurmukhiToRoman(text))
                else -> text
            }
        }
    }

    private val gurConsonants = mapOf(
        'ਕ' to "k", 'ਖ' to "kh", 'ਗ' to "g", 'ਘ' to "gh", 'ਙ' to "ng",
        'ਚ' to "ch", 'ਛ' to "chh", 'ਜ' to "j", 'ਝ' to "jh", 'ਞ' to "ny",
        'ਟ' to "t", 'ਠ' to "th", 'ਡ' to "d", 'ਢ' to "dh", 'ਣ' to "n",
        'ਤ' to "t", 'ਥ' to "th", 'ਦ' to "d", 'ਧ' to "dh", 'ਨ' to "n",
        'ਪ' to "p", 'ਫ' to "ph", 'ਬ' to "b", 'ਭ' to "bh", 'ਮ' to "m",
        'ਯ' to "y", 'ਰ' to "r", 'ਲ' to "l", 'ਵ' to "v", 'ੜ' to "r",
        'ਸ' to "s", 'ਹ' to "h",
        'ਸ਼' to "sh", 'ਖ਼' to "kh", 'ਗ਼' to "g", 'ਜ਼' to "z", 'ਫ਼' to "f", 'ਲ਼' to "l",
    )

    private val gurIndVowels = mapOf(
        'ਅ' to "a", 'ਆ' to "aa", 'ਇ' to "i", 'ਈ' to "ee", 'ਉ' to "u",
        'ਊ' to "oo", 'ਏ' to "e", 'ਐ' to "ai", 'ਓ' to "o", 'ਔ' to "au",
    )

    private val gurMatras = mapOf(
        'ਾ' to "aa", 'ਿ' to "i", 'ੀ' to "ee", 'ੁ' to "u", 'ੂ' to "oo",
        'ੇ' to "e", 'ੈ' to "ai", 'ੋ' to "o", 'ੌ' to "au",
    )

    private val devConsonants = mapOf(
        'क' to "k", 'ख' to "kh", 'ग' to "g", 'घ' to "gh", 'ङ' to "ng",
        'च' to "ch", 'छ' to "chh", 'ज' to "j", 'झ' to "jh", 'ञ' to "ny",
        'ट' to "t", 'ठ' to "th", 'ड' to "d", 'ढ' to "dh", 'ण' to "n",
        'त' to "t", 'थ' to "th", 'द' to "d", 'ध' to "dh", 'न' to "n",
        'प' to "p", 'फ' to "ph", 'ब' to "b", 'भ' to "bh", 'म' to "m",
        'य' to "y", 'र' to "r", 'ल' to "l", 'व' to "v", 'श' to "sh",
        'ष' to "sh", 'स' to "s", 'ह' to "h", 'ळ' to "l",
        'क़' to "q", 'ख़' to "kh", 'ग़' to "g", 'ज़' to "z", 'ड़' to "r", 'ढ़' to "rh", 'फ़' to "f",
    )

    private val devIndVowels = mapOf(
        'अ' to "a", 'आ' to "aa", 'इ' to "i", 'ई' to "ee", 'उ' to "u",
        'ऊ' to "oo", 'ऋ' to "ri", 'ए' to "e", 'ऐ' to "ai", 'ओ' to "o", 'औ' to "au",
    )

    private val devMatras = mapOf(
        'ा' to "aa", 'ि' to "i", 'ी' to "ee", 'ु' to "u", 'ू' to "oo",
        'ृ' to "ri", 'े' to "e", 'ै' to "ai", 'ो' to "o", 'ौ' to "au",
    )

    private val gurNuktaMap = mapOf('ਸ' to "sh", 'ਖ' to "kh", 'ਗ' to "g", 'ਜ' to "z", 'ਫ' to "f", 'ਲ' to "l")
    private val devNuktaMap = mapOf('क' to "q", 'ख' to "kh", 'ग' to "g", 'ज' to "z", 'ड' to "r", 'ढ' to "rh", 'फ' to "f")

    fun gurmukhiToRoman(text: String): String = buildString(text.length * 2) {
        var i = 0
        var geminateNext = false
        while (i < text.length) {
            val ch = text[i]
            val next = text.getOrNull(i + 1)
            when {
                ch == 'ੱ' -> { geminateNext = true; i++ }
                ch == '੍' -> i++
                ch == 'ੰ' || ch == 'ਂ' -> { append('n'); i++ }
                ch == '।' || ch == '॥' -> { append('.'); i++ }
                ch in '੦'..'੯' -> { append(('0'.code + (ch - '੦')).toChar()); i++ }
                ch in gurIndVowels -> {
                    append(gurIndVowels[ch])
                    i++
                }
                ch in gurConsonants -> {
                    val hasNukta = next == '਼'
                    val base = if (hasNukta) gurNuktaMap[ch] ?: gurConsonants.getValue(ch) else gurConsonants.getValue(ch)
                    if (hasNukta) i++
                    if (geminateNext) {
                        append(base.first())
                        geminateNext = false
                    }
                    append(base)
                    val after = text.getOrNull(i + 1)
                    when {
                        after == '੍' -> i += 2
                        after != null && after in gurMatras -> { append(gurMatras[after]); i += 2 }
                        after == 'ੰ' || after == 'ਂ' -> { append("an"); i += 2 }
                        after != null && (after in gurConsonants || after == 'ੱ') -> { append('a'); i++ }
                        else -> i++
                    }
                }
                ch in gurMatras -> { append(gurMatras[ch]); i++ }
                else -> { append(ch); geminateNext = false; i++ }
            }
        }
    }

    fun devanagariToRoman(text: String): String = buildString(text.length * 2) {
        var i = 0
        while (i < text.length) {
            val ch = text[i]
            val next = text.getOrNull(i + 1)
            when {
                ch == '्' -> i++
                ch == 'ं' || ch == 'ँ' -> { append('n'); i++ }
                ch == 'ः' -> { append('h'); i++ }
                ch == '।' || ch == '॥' -> { append('.'); i++ }
                ch in '०'..'९' -> { append(('0'.code + (ch - '०')).toChar()); i++ }
                ch in devIndVowels -> { append(devIndVowels[ch]); i++ }
                ch in devConsonants -> {
                    val hasNukta = next == '़'
                    val base = if (hasNukta) devNuktaMap[ch] ?: devConsonants.getValue(ch) else devConsonants.getValue(ch)
                    if (hasNukta) i++
                    append(base)
                    val after = text.getOrNull(i + 1)
                    when {
                        after == '्' -> i += 2
                        after != null && after in devMatras -> { append(devMatras[after]); i += 2 }
                        after == 'ं' || after == 'ँ' -> { append("an"); i += 2 }
                        after != null && after in devConsonants -> { append('a'); i++ }
                        else -> i++
                    }
                }
                ch in devMatras -> { append(devMatras[ch]); i++ }
                else -> { append(ch); i++ }
            }
        }
    }

    private val romanToGurConsonants = listOf(
        "chh" to "ਛ", "kh" to "ਖ", "gh" to "ਘ", "ng" to "ਙ", "ch" to "ਚ",
        "jh" to "ਝ", "ny" to "ਞ", "th" to "ਥ", "dh" to "ਧ", "ph" to "ਫ",
        "bh" to "ਭ", "sh" to "ਸ਼",
        "k" to "ਕ", "g" to "ਗ", "j" to "ਜ", "t" to "ਤ", "d" to "ਦ",
        "n" to "ਨ", "p" to "ਪ", "b" to "ਬ", "m" to "ਮ", "y" to "ਯ",
        "r" to "ਰ", "l" to "ਲ", "v" to "ਵ", "w" to "ਵ", "s" to "ਸ",
        "h" to "ਹ", "z" to "ਜ਼", "f" to "ਫ਼", "q" to "ਕ", "c" to "ਕ",
    )

    private val romanToGurVowels = listOf(
        "aa" to ("ਆ" to "ਾ"), "ee" to ("ਈ" to "ੀ"), "oo" to ("ਊ" to "ੂ"),
        "ai" to ("ਐ" to "ੈ"), "au" to ("ਔ" to "ੌ"), "ou" to ("ਔ" to "ੌ"),
        "a" to ("ਅ" to ""), "i" to ("ਇ" to "ਿ"), "u" to ("ਉ" to "ੁ"),
        "e" to ("ਏ" to "ੇ"), "o" to ("ਓ" to "ੋ"),
    )

    private val romanToDevConsonants = listOf(
        "chh" to "छ", "kh" to "ख", "gh" to "घ", "ng" to "ङ", "ch" to "च",
        "jh" to "झ", "ny" to "ञ", "th" to "थ", "dh" to "ध", "ph" to "फ",
        "bh" to "भ", "sh" to "श",
        "k" to "क", "g" to "ग", "j" to "ज", "t" to "त", "d" to "द",
        "n" to "न", "p" to "प", "b" to "ब", "m" to "म", "y" to "य",
        "r" to "र", "l" to "ल", "v" to "व", "w" to "व", "s" to "स",
        "h" to "ह", "z" to "ज़", "f" to "फ़", "q" to "क़", "c" to "क",
    )

    private val romanToDevVowels = listOf(
        "aa" to ("आ" to "ा"), "ee" to ("ई" to "ी"), "oo" to ("ऊ" to "ू"),
        "ai" to ("ऐ" to "ै"), "au" to ("औ" to "ौ"), "ou" to ("औ" to "ौ"),
        "a" to ("अ" to ""), "i" to ("इ" to "ि"), "u" to ("उ" to "ु"),
        "e" to ("ए" to "े"), "o" to ("ओ" to "ो"),
    )

    fun romanToGurmukhi(text: String): String =
        romanToIndic(text, romanToGurConsonants, romanToGurVowels, virama = "੍", nasal = "ੰ")

    fun romanToDevanagari(text: String): String =
        romanToIndic(text, romanToDevConsonants, romanToDevVowels, virama = "्", nasal = "ं")

    private fun romanToIndic(
        text: String,
        consonants: List<Pair<String, String>>,
        vowels: List<Pair<String, Pair<String, String>>>,
        virama: String,
        nasal: String,
    ): String {
        val lower = text.lowercase()
        return buildString(text.length * 2) {
            var i = 0
            var afterConsonant = false
            while (i < lower.length) {
                val ch = lower[i]
                if (!ch.isLetter()) {
                    append(text[i])
                    afterConsonant = false
                    i++
                    continue
                }
                val rem = lower.substring(i)
                val vMatch = vowels.firstOrNull { rem.startsWith(it.first) }
                if (vMatch != null) {
                    val (indep, matra) = vMatch.second
                    if (afterConsonant) {
                        append(matra)
                        afterConsonant = false
                    } else {
                        append(indep)
                    }
                    i += vMatch.first.length
                    continue
                }
                if (rem.startsWith("n") && rem.length > 1 && consonants.any { rem.substring(1).startsWith(it.first) } && afterConsonant) {
                    append(nasal)
                    afterConsonant = false
                    i++
                    continue
                }
                val cMatch = consonants.firstOrNull { rem.startsWith(it.first) }
                if (cMatch != null) {
                    if (afterConsonant) append(virama)
                    append(cMatch.second)
                    afterConsonant = true
                    i += cMatch.first.length
                    continue
                }
                append(text[i])
                afterConsonant = false
                i++
            }
        }
    }
}
