"""CRC32 e lunghezza dell'immagine da cui nasce il C generato.

L'eseguibile rifiuta un'immagine diversa da quella che ha generato il codice:
questo script scrive l'header con le costanti.

    python tools/crc_immagine.py <immagine> <output.h>
"""
import sys
import zlib


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 1
    path, out = sys.argv[1], sys.argv[2]
    dati = open(path, "rb").read()
    crc = zlib.crc32(dati) & 0xFFFFFFFF
    with open(out, "w") as f:
        f.write("/* generato da tools/crc_immagine.py */\n")
        f.write("#define AMIGA_IMAGE_CRC32 0x%08xUL\n" % crc)
        f.write("#define AMIGA_IMAGE_LUNGHEZZA %dUL\n" % len(dati))
    print("crc32 %08x, %d byte -> %s" % (crc, len(dati), out))
    return 0


if __name__ == "__main__":
    sys.exit(main())
