package app.absentmotion.pc

import app.absentmotion.fonts.DaFontCategory
import app.absentmotion.fonts.DaFontClient
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class DaFontClientTest {
    @Test fun pageLinksAvoidFirstPageParametersAndEncodeSearch() {
        assertEquals("https://www.dafont.com/top.php", DaFontClient.pageUrl(DaFontCategory.Top, "", 1))
        assertEquals("https://www.dafont.com/top.php?page=2", DaFontClient.pageUrl(DaFontCategory.Top, "  ", 2))
        assertEquals("https://www.dafont.com/theme.php?cat=603", DaFontClient.pageUrl(DaFontCategory.Handwritten, "", 1))
        assertEquals("https://www.dafont.com/theme.php?cat=603&page=3", DaFontClient.pageUrl(DaFontCategory.Handwritten, "", 3))
        assertEquals("https://www.dafont.com/search.php?q=comic+neue&page=2", DaFontClient.pageUrl(DaFontCategory.Top, " comic neue ", 2))
        assertEquals("https://www.dafont.com/search.php?q=a%26b%3Dc&page=1", DaFontClient.pageUrl(DaFontCategory.Top, "a&b=c", 0))
    }

    @Test fun parsesEntriesEntitiesUrlsAndPagination() {
        val html = """
            <a href="top.php?page=2">2</a><a href="top.php?page=3">3</a>
            <a name="1"></a>
            <div class="lv1left dfbg"><a href="comic_neue.font"><strong>Comic &amp; Neue</strong></a></div>
            <div class="lv2right"><a href="./faq.php#copyright">Free for personal use</a></div>
            <div class="dlbox"><a class="dl" href="//dl.dafont.com/dl/?f=comic_neue">Download</a></div>
            <div style="background-image:url('/img/preview/c/o/comic_neue0.png')"></div>
            <a name="2"></a>
            <div class="lv1left dfbg"><a href="comic_neue.font"><strong>Comic &amp; Neue</strong></a></div>
            <div class="lv2right"><a href="./faq.php#copyright">Free for personal use</a></div>
            <div class="dlbox"><a class="dl" href="//dl.dafont.com/dl/?f=comic_neue">Download</a></div>
        """.trimIndent()
        val first = DaFontClient.parsePage(html, 1)
        assertEquals(1, first.entries.size)
        assertEquals("Comic & Neue", first.entries[0].name)
        assertEquals("Free for personal use", first.entries[0].license)
        assertEquals("https://www.dafont.com/img/preview/c/o/comic_neue0.png", first.entries[0].previewUrl)
        assertEquals("https://dl.dafont.com/dl/?f=comic_neue", first.entries[0].downloadUrl)
        assertEquals(2, first.nextPage)
        assertEquals(3, DaFontClient.parsePage(html, 2).nextPage)
        assertNull(DaFontClient.parsePage(html, 3).nextPage)
    }
}
