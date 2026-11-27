#!/usr/bin/env python3
"""Build a small EPUB that exercises the inkdesk EPUB path (for host tests).

    python3 tools/host-render/make_test_epub.py /tmp/test.epub
"""
import sys
import zipfile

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
<p>Kiểu qua CSS: <span class="it">nghiêng bằng class</span>, <span class="bd">đậm bằng span.bd</span>,
<span style="font-style: italic; font-weight: bold">đậm nghiêng bằng style</span>, <em>em</em> và <strong>strong <i>lồng nghiêng</i></strong>; dấu<i> cách </i>ở mép.</p>
<p>Tiếng Việt gõ dấu tách rời: Tiếng Việt.</p>
</body></html>"""

c2 = """<?xml version="1.0" encoding="utf-8"?>
<html xmlns="http://www.w3.org/1999/xhtml"><body>
<h2>Chương 2</h2>
""" + "\n".join(f"<p id=\"p{i}\">Đoạn số {i}: Trăm năm trong cõi người ta, chữ tài chữ mệnh khéo là ghét nhau. "
                  f"Trải qua một cuộc bể dâu, những điều trông thấy mà đau đớn lòng.</p>" for i in range(1, 31)) + """
</body></html>"""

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
print(out)
