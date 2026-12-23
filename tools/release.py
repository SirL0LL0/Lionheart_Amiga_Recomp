"""Il pacchetto della release: solo i file elencati qui, mai i dati del gioco.

    python tools/release.py 1.0        # da build/cmake a dist/Lionheart_Amiga_Recomp-v1.0-win64.zip
"""
import pathlib
import sys
import zipfile

R = pathlib.Path(__file__).resolve().parent.parent
B = R / "build/cmake"
E = R / "external"


def sdl2():
    for riga in (B / "CMakeCache.txt").read_text(encoding="utf-8").splitlines():
        if riga.startswith("LIONHEART_SDL2_DIR"):
            return pathlib.Path(riga.split("=", 1)[1])


def main():
    nome = "Lionheart_Amiga_Recomp-v%s-win64" % sys.argv[1]
    file = {"LionheartRecomp.exe": B / "LionheartRecomp.exe", "SDL2.dll": B / "SDL2.dll",
            "README.md": R / "README.md", "THIRD_PARTY.md": R / "THIRD_PARTY.md",
            "licenses/m68k-recomp-core.txt": E / "m68k-recomp-core/LICENSE",
            "licenses/recomp-ui.txt": E / "recomp-ui/LICENSE",
            "licenses/imgui.txt": E / "recomp-ui/src/third_party/imgui/LICENSE.txt",
            "licenses/musashi.txt": E / "musashi/readme.txt",
            "licenses/softfloat.txt": E / "musashi/softfloat/README.txt",
            "licenses/fonts.md": E / "recomp-ui/assets/common/fonts/NOTICE.md",
            "licenses/images.md": E / "recomp-ui/assets/common/img/NOTICE.md",
            "licenses/SDL2.txt": sdl2() / "LICENSE.txt"}
    for f in sorted((R / "licenses").glob("*.txt")):
        file["licenses/" + f.name] = f
    for f in sorted((R / "media").glob("*.png")):
        file["media/" + f.name] = f
    for f in sorted((B / "assets").rglob("*")):
        if f.is_file():
            file["assets/" + f.relative_to(B / "assets").as_posix()] = f
    (R / "dist").mkdir(exist_ok=True)
    uscita = R / "dist" / (nome + ".zip")
    with zipfile.ZipFile(uscita, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for dentro, f in file.items():
            z.write(f, nome + "/" + dentro)
    print(uscita, uscita.stat().st_size)
    for dentro in file:
        print("  ", dentro)


main()
