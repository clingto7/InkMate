# Runtime dependency: pypdfium2==5.15.2

import base64
import json
import struct
import sys
from io import BytesIO

import pypdfium2 as pdfium


def read_exact(size):
    chunks = bytearray()
    while len(chunks) < size:
        chunk = sys.stdin.buffer.read(size - len(chunks))
        if not chunk:
            raise EOFError("PDF input ended unexpectedly")
        chunks.extend(chunk)
    return bytes(chunks)


def reply(value):
    sys.stdout.write(json.dumps(value, separators=(",", ":")) + "\n")
    sys.stdout.flush()


def main():
    try:
        pdf_size = struct.unpack(">Q", read_exact(8))[0]
        pdf_bytes = read_exact(pdf_size)
        document = pdfium.PdfDocument(pdf_bytes)
        if len(document) == 0:
            raise ValueError("The PDF contains no pages")
        pages = []
        for index in range(len(document)):
            page = document[index]
            try:
                width, height = page.get_size()
                pages.append({
                    "widthPoints": width,
                    "heightPoints": height,
                    "rotation": page.get_rotation(),
                    "cropBox": page.get_cropbox(),
                })
            finally:
                page.close()
        reply({"ok": True, "pages": pages})

        for line in sys.stdin.buffer:
            request = json.loads(line.decode("utf-8"))
            if request.get("op") == "close":
                break
            if request.get("op") not in ("render", "text"):
                raise ValueError("Unknown PDF worker operation")
            index = request.get("page")
            if not isinstance(index, int) or index < 0 or index >= len(document):
                raise ValueError("PDF page index is out of range")
            if request["op"] == "text":
                page = document[index]
                try:
                    text_page = page.get_textpage()
                    try:
                        text = text_page.get_text_bounded().replace("\r\n", "\n")
                    finally:
                        text_page.close()
                finally:
                    page.close()
                reply({"ok": True, "pageIndex": index, "text": text})
                continue
            page = document[index]
            try:
                width, height = page.get_size()
                pixel_scale = min(2.0, 2048.0 / max(width, height), (4_000_000.0 / (width * height)) ** 0.5)
                bitmap = page.render(scale=pixel_scale, fill_color=(255, 255, 255, 255))
                try:
                    image = bitmap.to_pil()
                    try:
                        output = BytesIO()
                        image.save(output, format="PNG")
                        reply({"ok": True, "page": index,
                               "pngBase64": base64.b64encode(output.getvalue()).decode("ascii")})
                    finally:
                        image.close()
                finally:
                    bitmap.close()
            finally:
                page.close()
        document.close()
    except Exception as error:
        reply({"ok": False, "error": str(error)})
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
