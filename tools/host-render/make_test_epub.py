#!/usr/bin/env python3
"""Build a small EPUB that exercises the inkdesk EPUB path (for host tests).

    python3 tools/host-render/make_test_epub.py /tmp/test.epub

With Pillow installed (the ESP-IDF python env has it) the book also gets
pictures: a large JPEG cover in an SVG, a transparent PNG used twice, a
progressive JPEG (not supported: skipped) and a 10 px ornament (skipped).
"""
import io
import sys
import zipfile

try:
    from PIL import Image, ImageDraw
except ImportError:
    Image = None

out = sys.argv[1] if len(sys.argv) > 1 else "/tmp/inkdesk-test.epub"

container = """<?xml version="1.0"?>
<container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container">
  <rootfiles><rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/></rootfiles>
</container>"""

opf = """<?xml version="1.0" encoding="utf-8"?>
<package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="id">
  <metadata xmlns:dc="http://purl.org/dc/elements/1.1/">
    <dc:title>Sách thử EPUB &amp; tiếng Việt</dc:title>
  </metadata>
  <manifest>
    <item id="cover" href="Text/cover.xhtml" media-type="application/xhtml+xml"/>
    <item id="c1" href="Text/Chapter%201.xhtml" media-type="application/xhtml+xml"/>
    <item id='c2' href='Text/../Text/c2.xhtml#top' media-type='application/xhtml+xml'/>
    <item id="css" href="Styles/s.css" media-type="text/css"/>
    <item id="nav" href="nav.xhtml" media-type="application/xhtml+xml" properties="nav"/>
  </manifest>
  <spine><itemref idref="cover"/><itemref idref="c1"/><itemref idref="c2"/></spine>
</package>"""

cover = """<?xml version="1.0" encoding="utf-8"?>
<html xmlns="http://www.w3.org/1999/xhtml"><head><title>Bìa</title><style>p{color:red}</style></head>
<body><svg xmlns="http://www.w3.org/2000/svg"><image href="../Images/cover.jpg"/><text>không hiện</text></svg></body></html>"""

c1 = """<?xml version="1.0" encoding="utf-8"?>
<html xmlns="http://www.w3.org/1999/xhtml"><head><title>Chương 1</title>
<link rel="stylesheet" href="../Styles/s.css"/><script>var x = "<p>không hiện</p>";</script></head>
<body>
<h1 class="chapter">Chương 1: Mở đầu</h1>
<p>Đây là đoạn   văn thứ nhất,
   có xuống dòng giữa câu và <i>chữ nghiêng</i>, <b>chữ đậm</b> nằm trong đoạn.</p>
<p>Ký tự đặc biệt: &amp; &lt;thẻ&gt; &quot;ngoặc kép&quot; &#8220;cong&#8221; &#x2014; gạch dài &hellip; &nbsp;cách&nbsp;cứng.</p>
<!-- chú thích <p>không hiện</p> -->
<div><p>Đoạn lồng trong div.</p>Chữ sau đoạn lồng.<br/>Dòng sau thẻ br.</div>
<ul><li>Mục một</li><li>Mục hai</li></ul>
<p><img src="../Images/photo.png" alt="ảnh PNG trong suốt"/></p>
<p>Chữ trước <img src="../Images/dot.png"/> hình trang trí nhỏ (bỏ qua) và JPEG progressive:</p>
<div><img src="../Images/prog.jpg"/></div>
<p>Kiểu qua CSS: <span class="it">nghiêng bằng class</span>, <span class="bd">đậm bằng span.bd</span>,
<span style="font-style: italic; font-weight: bold">đậm nghiêng bằng style</span>, <em>em</em> và <strong>strong <i>lồng nghiêng</i></strong>; dấu<i> cách </i>ở mép.</p>
<p>Tiếng Việt gõ dấu tách rời: Tiếng Việt.</p>
</body></html>"""

c2 = """<?xml version="1.0" encoding="utf-8"?>
<html xmlns="http://www.w3.org/1999/xhtml"><body>
<h2>Chương 2</h2>
""" + "\n".join(f"<p id=\"p{i}\">Đoạn số {i}: Trăm năm trong cõi người ta, chữ tài chữ mệnh khéo là ghét nhau. "
                  f"Trải qua một cuộc bể dâu, những điều trông thấy mà đau đớn lòng.</p>"
                  + ("\n<p><img src=\"../Images/photo.png\"/></p>" if i == 12 else "") for i in range(1, 31)) + """
</body></html>"""


def pictures():
    """name -> bytes of the test pictures (empty without Pillow)."""
    if Image is None:
        return {}
    files = {}
    cover = Image.new("L", (1200, 1800), 255)
    d = ImageDraw.Draw(cover)
    for y in range(1800):  # vertical gradient
        d.line([(0, y), (1199, y)], fill=int(255 * y / 1799))
    d.rectangle([100, 100, 1100, 400], fill=255, outline=0, width=12)
    d.ellipse([350, 700, 850, 1200], fill=0)
    buf = io.BytesIO()
    cover.convert("RGB").save(buf, "JPEG", quality=85)
    files["cover.jpg"] = buf.getvalue()
    photo = Image.new("RGBA", (900, 500), (0, 0, 0, 0))  # transparent background
    d = ImageDraw.Draw(photo)
    for x in range(900):
        d.line([(x, 120), (x, 380)], fill=(x * 255 // 899, 80, 255 - x * 255 // 899, 255))
    d.ellipse([20, 20, 220, 220], fill=(255, 0, 0, 128))
    buf = io.BytesIO()
    photo.save(buf, "PNG")
    files["photo.png"] = buf.getvalue()
    buf = io.BytesIO()
    cover.resize((300, 450)).convert("RGB").save(buf, "JPEG", progressive=True)
    files["prog.jpg"] = buf.getvalue()
    buf = io.BytesIO()
    Image.new("L", (10, 10), 0).save(buf, "PNG")
    files["dot.png"] = buf.getvalue()
    return files

nav = """<?xml version="1.0" encoding="utf-8"?>
<html xmlns="http://www.w3.org/1999/xhtml" xmlns:epub="http://www.idpf.org/2007/ops"><body>
<nav epub:type="landmarks"><ol><li><a href="Text/cover.xhtml">Bìa (landmark, bỏ qua)</a></li></ol></nav>
<nav epub:type="toc"><h1>Mục lục</h1><ol>
  <li><a href="Text/Chapter%201.xhtml">Chương 1: <span>Mở đầu</span></a></li>
  <li><a href="Text/c2.xhtml">Chương 2</a><ol>
    <li><a href="Text/c2.xhtml#p10">Đoạn mười</a></li>
    <li><a href="Text/c2.xhtml#p25">Đoạn hai mươi lăm &amp; tiếp</a></li>
  </ol></li>
  <li><a href="Text/missing.xhtml">Không có trong spine</a></li>
</ol></nav></body></html>"""

with zipfile.ZipFile(out, "w") as z:
    z.writestr(zipfile.ZipInfo("mimetype"), "application/epub+zip", compress_type=zipfile.ZIP_STORED)
    z.writestr("META-INF/container.xml", container, compress_type=zipfile.ZIP_DEFLATED)
    z.writestr("OEBPS/content.opf", opf, compress_type=zipfile.ZIP_DEFLATED)
    z.writestr("OEBPS/Text/cover.xhtml", cover, compress_type=zipfile.ZIP_DEFLATED)
    z.writestr("OEBPS/Text/Chapter 1.xhtml", c1, compress_type=zipfile.ZIP_DEFLATED)
    z.writestr("OEBPS/Text/c2.xhtml", c2, compress_type=zipfile.ZIP_STORED)
    z.writestr("OEBPS/nav.xhtml", nav, compress_type=zipfile.ZIP_DEFLATED)
    z.writestr("OEBPS/Styles/s.css",
               "/* test */ p { text-indent: 1em }\n@media print { .it { font-style: normal } }\n"
               ".it { font-style: italic }\nspan.bd, h9 { font-weight: 700 }\n",
               compress_type=zipfile.ZIP_DEFLATED)
    for name, data in pictures().items():
        z.writestr("OEBPS/Images/" + name, data, compress_type=zipfile.ZIP_STORED)
print(out)
