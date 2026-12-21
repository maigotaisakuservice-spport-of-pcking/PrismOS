#!/usr/bin/env python3
"""PrismOS PDF ビューアー用の組み込みサンプル PDF を作る。

shell/sample_pdf.h に C のバイト列として書き出す。
内容は本物の PDF 1.4 で、2 ページ、圧縮コンテンツ
ストリーム、標準フォントのテキスト、図形、画像
XObject (FlateDecode の RGB)、しおり (Outlines) を
含む。PDF ビューアーの動作確認と QEMU テストが使う。

使い方:
    python3 scripts/make-sample-pdf.py
        shell/sample_pdf.h と build/sample.pdf を書き出す。
"""

import os
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def stream_obj(dict_extra, data, compress=True):
    if compress:
        raw = zlib.compress(data)
        filt = " /Filter /FlateDecode"
    else:
        raw = data
        filt = ""
    head = ("<< /Length %d%s%s >>\nstream\n"
            % (len(raw), filt, dict_extra)).encode()
    return head + raw + b"\nendstream"


def image_data(w, h):
    """16x16 のグラデーション (RGB)。"""
    out = bytearray()
    for y in range(h):
        for x in range(w):
            out += bytes((x * 255 // (w - 1),
                          y * 255 // (h - 1), 128))
    return bytes(out)


def build_pdf():
    page1 = (
        "0.85 0.92 1 rg 0 0 420 595 re f\n"
        "1 1 1 rg 30 60 360 470 re f\n"
        "0.1 0.3 0.7 rg 30 500 360 65 re f\n"
        "BT /F2 24 Tf 1 1 1 rg 48 522 Td "
        "(PrismOS PDF Viewer) Tj ET\n"
        "BT /F1 12 Tf 0 0 0 rg 48 478 Td "
        "(This sample document is rendered by the) Tj "
        "0 -18 Td (built-in PDF viewer. Text, shapes) Tj "
        "0 -18 Td (and images are drawn for real.) Tj ET\n"
        "0.85 0.15 0.15 rg 48 380 120 44 re f\n"
        "0.1 0.5 0.2 RG 3 w 48 360 m 168 360 l S\n"
        "0.1 0.2 0.8 RG 2 w 250 402 m 250 426 270 444 "
        "294 444 c 318 444 338 426 338 402 c "
        "338 378 318 360 294 360 c 270 360 250 378 "
        "250 402 c S\n"
        "q 96 0 0 96 48 220 cm /Im1 Do Q\n"
        "BT /F1 11 Tf 0.3 0.3 0.3 rg 160 300 Td "
        "[(Kerning) -120 ( test) 80 ( TJ)] TJ ET\n"
        "BT /F3 13 Tf 0 0 0 rg 48 180 Td "
        "(Times-Roman sample line.) Tj ET\n"
        "BT /F1 10 Tf 0.4 0.4 0.4 rg 48 90 Td "
        "(Page 1 of 2 - press n for the next page) Tj ET\n"
    ).encode()
    page2 = (
        "1 1 1 rg 0 0 420 595 re f\n"
        "BT /F2 20 Tf 0.1 0.3 0.7 rg 48 520 Td "
        "(Second page) Tj ET\n"
        "BT /F1 12 Tf 0 0 0 rg 48 488 Td "
        "(Outlines, zoom and scroll work here.) Tj "
        "0 -18 Td (Annotations are saved next to the) Tj "
        "0 -18 Td (document as a sidecar file.) Tj ET\n"
        "0 0 0 RG 1 w\n"
        "48 430 m 372 430 l S 48 404 m 372 404 l S "
        "48 378 m 372 378 l S\n"
        "48 430 m 48 378 l S 156 430 m 156 378 l S "
        "264 430 m 264 378 l S 372 430 m 372 378 l S\n"
        "BT /F1 11 Tf 0 0 0 rg 56 412 Td (Item) Tj "
        "108 0 Td (Count) Tj 108 0 Td (Note) Tj ET\n"
        "BT /F1 11 Tf 0 0 0 rg 56 386 Td (Pages) Tj "
        "108 0 Td (2) Tj 108 0 Td (ok) Tj ET\n"
        "q 0.866 0.5 -0.5 0.866 90 240 cm "
        "BT /F2 16 Tf 0.7 0.2 0.2 rg 0 0 Td "
        "(Rotated text) Tj ET Q\n"
        "BT /F1 10 Tf 0.4 0.4 0.4 rg 48 90 Td "
        "(Page 2 of 2 - press p to go back) Tj ET\n"
    ).encode()

    objs = []
    objs.append(b"<< /Type /Catalog /Pages 2 0 R "
                b"/Outlines 9 0 R /PageMode /UseOutlines >>")
    objs.append(b"<< /Type /Pages /Kids [3 0 R 4 0 R] "
                b"/Count 2 >>")
    objs.append(
        b"<< /Type /Page /Parent 2 0 R "
        b"/MediaBox [0 0 420 595] /Contents 5 0 R "
        b"/Resources << /Font << /F1 7 0 R /F2 8 0 R "
        b"/F3 12 0 R >> /XObject << /Im1 11 0 R >> >> >>")
    objs.append(
        b"<< /Type /Page /Parent 2 0 R "
        b"/MediaBox [0 0 420 595] /Contents 6 0 R "
        b"/Resources << /Font << /F1 7 0 R /F2 8 0 R "
        b"/F3 12 0 R >> >> >>")
    objs.append(stream_obj("", page1))
    objs.append(stream_obj("", page2))
    objs.append(b"<< /Type /Font /Subtype /Type1 "
                b"/BaseFont /Helvetica "
                b"/Encoding /WinAnsiEncoding >>")
    objs.append(b"<< /Type /Font /Subtype /Type1 "
                b"/BaseFont /Helvetica-Bold "
                b"/Encoding /WinAnsiEncoding >>")
    objs.append(b"<< /Type /Outlines /First 10 0 R "
                b"/Last 13 0 R /Count 2 >>")
    objs.append(b"<< /Title (First page) /Parent 9 0 R "
                b"/Dest [3 0 R /XYZ 0 595 null] "
                b"/Next 13 0 R >>")
    objs.append(stream_obj(
        " /Type /XObject /Subtype /Image /Width 16 "
        "/Height 16 /ColorSpace /DeviceRGB "
        "/BitsPerComponent 8", image_data(16, 16)))
    objs.append(b"<< /Type /Font /Subtype /Type1 "
                b"/BaseFont /Times-Roman "
                b"/Encoding /WinAnsiEncoding >>")
    objs.append(b"<< /Title (Second page) /Parent 9 0 R "
                b"/Dest [4 0 R /XYZ 0 595 null] "
                b"/Prev 10 0 R >>")
    objs.append(b"<< /Title (PrismOS Sample Document) "
                b"/Author (Tekipaki PC inc.) "
                b"/Creator (PrismOS) >>")

    out = bytearray(b"%PDF-1.4\n%\xe2\xe3\xcf\xd3\n")
    offsets = []
    for i, body in enumerate(objs, start=1):
        offsets.append(len(out))
        out += ("%d 0 obj\n" % i).encode() + body + b"\nendobj\n"
    xref = len(out)
    out += ("xref\n0 %d\n" % (len(objs) + 1)).encode()
    out += b"0000000000 65535 f \n"
    for off in offsets:
        out += ("%010d 00000 n \n" % off).encode()
    out += ("trailer\n<< /Size %d /Root 1 0 R /Info 14 0 R >>\n"
            "startxref\n%d\n%%%%EOF\n"
            % (len(objs) + 1, xref)).encode()
    return bytes(out)


def main():
    data = build_pdf()
    header = os.path.join(ROOT, "shell", "sample_pdf.h")
    lines = []
    lines.append("/* Generated by scripts/make-sample-pdf.py. "
                 "Do not edit by hand; regenerate. */")
    lines.append("#ifndef PRISM_SAMPLE_PDF_H")
    lines.append("#define PRISM_SAMPLE_PDF_H")
    lines.append("")
    lines.append("#include <stddef.h>")
    lines.append("")
    lines.append("static const unsigned char "
                 "prism_sample_pdf[] = {")
    for i in range(0, len(data), 12):
        chunk = ", ".join("0x%02x" % b
                          for b in data[i:i + 12])
        lines.append("    %s," % chunk)
    lines.append("};")
    lines.append("static const size_t prism_sample_pdf_len = "
                 "sizeof(prism_sample_pdf);")
    lines.append("")
    lines.append("#endif /* PRISM_SAMPLE_PDF_H */")
    lines.append("")
    with open(header, "w") as f:
        f.write("\n".join(lines))
    build = os.path.join(ROOT, "build")
    os.makedirs(build, exist_ok=True)
    with open(os.path.join(build, "sample.pdf"), "wb") as f:
        f.write(data)
    print("wrote %s (%d bytes)" % (header, len(data)))


if __name__ == "__main__":
    main()
