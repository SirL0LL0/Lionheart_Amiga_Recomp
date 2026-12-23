"""BMP a 24/32 bit (i quadri del runner) -> PNG, senza librerie esterne.

    python tools/bmp_png.py quadro.bmp [uscita.png] [scala]
"""
import struct
import sys
import zlib


def leggi_bmp(nome):
    d = open(nome, "rb").read()
    off, = struct.unpack_from("<I", d, 10)
    w, h, _, bpp = struct.unpack_from("<iiHH", d, 18)
    giu = h > 0
    h = abs(h)
    passo = (w * bpp // 8 + 3) & ~3
    righe = []
    for y in range(h):
        r = (h - 1 - y) if giu else y
        p = off + r * passo
        riga = bytearray()
        for x in range(w):
            b, g, rr = d[p + x * bpp // 8:p + x * bpp // 8 + 3]
            riga += bytes((rr, g, b))
        righe.append(bytes(riga))
    return w, h, righe


def scrivi_png(nome, w, h, righe, scala=1):
    def blocco(tipo, dati):
        return struct.pack(">I", len(dati)) + tipo + dati + struct.pack(">I", zlib.crc32(tipo + dati) & 0xFFFFFFFF)
    grezzo = bytearray()
    for r in righe:
        if scala > 1:
            r = b"".join(r[i:i + 3] * scala for i in range(0, len(r), 3))
        for _ in range(scala):
            grezzo += b"\0" + r
    png = b"\x89PNG\r\n\x1a\n" + blocco(b"IHDR", struct.pack(">IIBBBBB", w * scala, h * scala, 8, 2, 0, 0, 0))
    png += blocco(b"IDAT", zlib.compress(bytes(grezzo), 9)) + blocco(b"IEND", b"")
    open(nome, "wb").write(png)


if __name__ == "__main__":
    src = sys.argv[1]
    dst = sys.argv[2] if len(sys.argv) > 2 else src[:-4] + ".png"
    scala = int(sys.argv[3]) if len(sys.argv) > 3 else 2
    w, h, righe = leggi_bmp(src)
    scrivi_png(dst, w, h, righe, scala)
