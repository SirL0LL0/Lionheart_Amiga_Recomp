cmake_minimum_required(VERSION 3.16)
project(LionheartRecomp C CXX RC)

# Lionheart (Amiga, Thalion 1992) - port nativo per ricompilazione statica.
#
# Catena di lavoro:
#   1. i quattro dischi originali (IPF) in originals/
#   2. cmake -S . -B build/cmake -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
#   3. cmake --build build/cmake     (tools/crea_immagine.c fa l'immagine, il ricompilatore il C)
#
# Il C generato non si modifica a mano.

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

set(LIONHEART_SDL2_DIR "$ENV{SDL2_DIR}" CACHE PATH
    "SDL2 development package (include/ and lib/x64/): -DLIONHEART_SDL2_DIR=... or the SDL2_DIR environment variable")
if(NOT LIONHEART_SDL2_DIR)
    message(FATAL_ERROR "Set LIONHEART_SDL2_DIR (or SDL2_DIR) to the SDL2 development package (SDL2-devel-2.x-mingw or -VC)")
endif()
option(LIONHEART_LAUNCHER "Launcher recomp-ui all'avvio" ON)
set(LIONHEART_DISK1 "${CMAKE_SOURCE_DIR}/originals/Lionheart_AmigaDisk1.ipf" CACHE FILEPATH
    "Disk 1 of the game (IPF); the other three are found in the same folder by their CRC32")
if(NOT EXISTS "${LIONHEART_DISK1}")
    message(FATAL_ERROR "Original disk not found: ${LIONHEART_DISK1} (put the four IPF files in originals/ or set LIONHEART_DISK1)")
endif()

# m68k-recomp-core: tre piccole aggiunte per Lionheart (il PC dopo un trap, le funzioni coperte da un overlay)
set(CORE_DIR "${CMAKE_SOURCE_DIR}/external/m68k-recomp-core")
file(READ "${CORE_DIR}/profiles/genesis/code_generator.c" CORE_TESTO)
if(NOT CORE_TESTO MATCHES "g_recomp_indirizzo_bloccato")
    find_package(Git REQUIRED)
    execute_process(COMMAND "${GIT_EXECUTABLE}" apply --ignore-whitespace "${CMAKE_SOURCE_DIR}/tools/m68k-recomp-core.patch"
                    WORKING_DIRECTORY "${CORE_DIR}" RESULT_VARIABLE ESITO)
    if(ESITO)
        message(FATAL_ERROR "tools/m68k-recomp-core.patch does not apply to external/m68k-recomp-core")
    endif()
endif()

# --- ricompilatore ----------------------------------------------------------
add_subdirectory(amigarecomp/recompiler)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

# Il codice che manca lo esegue l'interprete Musashi, che lo aggiunge a
# game/funzioni_scoperte.toml per la build dopo (game/lionheart_musashi.c).
set(MUSASHI_DIR "${CMAKE_SOURCE_DIR}/external/musashi")
add_executable(m68kmake "${MUSASHI_DIR}/m68kmake.c")
set(MUSASHI_GEN "${CMAKE_BINARY_DIR}/musashi")
add_custom_command(
    OUTPUT "${MUSASHI_GEN}/m68kops.c" "${MUSASHI_GEN}/m68kops.h"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${MUSASHI_GEN}"
    COMMAND m68kmake "${MUSASHI_GEN}" "${MUSASHI_DIR}/m68k_in.c"
    DEPENDS m68kmake "${MUSASHI_DIR}/m68k_in.c"
    COMMENT "Musashi: m68kops.c"
    VERBATIM)
set(INTERPRETE_SOURCES game/lionheart_musashi.c "${MUSASHI_DIR}/m68kcpu.c" "${MUSASHI_GEN}/m68kops.c"
                       "${MUSASHI_DIR}/softfloat/softfloat.c")
# --- il C generato -----------------------------------------------------------
find_program(LIONHEART_NM llvm-nm REQUIRED)
find_program(LIONHEART_OBJCOPY llvm-objcopy REQUIRED)
set(LIONHEART_INCLUDE_GIOCO
    "${MUSASHI_DIR}" "${MUSASHI_GEN}"
    "${CMAKE_SOURCE_DIR}/amigarecomp/runner" "${CMAKE_SOURCE_DIR}/amigarecomp/runner/include"
    "${CMAKE_SOURCE_DIR}/game" "${CMAKE_SOURCE_DIR}/build")

# l'immagine della memoria, dai dischi dell'utente
add_executable(crea_immagine tools/crea_immagine.c game/lionheart_dischi.c game/imploder.c)
target_include_directories(crea_immagine PRIVATE game amigarecomp/runner)
set(LIONHEART_IMAGE "${CMAKE_BINARY_DIR}/immagine/lionheart_mem.bin")
add_custom_command(
    OUTPUT "${LIONHEART_IMAGE}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/immagine"
    COMMAND crea_immagine "${LIONHEART_DISK1}" "${LIONHEART_IMAGE}"
    DEPENDS crea_immagine "${LIONHEART_DISK1}"
    COMMENT "lionheart_mem.bin dai dischi originali"
    VERBATIM)
add_custom_target(immagine_dai_dischi DEPENDS "${LIONHEART_IMAGE}")

function(lionheart_codice V IMMAGINE TOML IMMEDIATI SCOPERTE)
    set(GEN_DIR "${CMAKE_BINARY_DIR}/generato_${V}")
    set(GEN_FILES "${GEN_DIR}/lionheart_decls.h" "${GEN_DIR}/lionheart_dispatch.c"
                  "${GEN_DIR}/lionheart_layout.c" "${GEN_DIR}/lionheart_cycles.c")
    # N. di "part" da tenere allineato a GENESIS_SPLIT_PART_COUNT del ricompilatore
    foreach(i RANGE 0 31)
        if(i LESS 10)
            set(i "0${i}")
        endif()
        list(APPEND GEN_FILES "${GEN_DIR}/lionheart_part${i}.c")
    endforeach()
    # percorsi relativi per il ricompilatore (gli eseguibili C su Windows e i caratteri non ASCII)
    file(RELATIVE_PATH IMMAGINE_REL "${CMAKE_SOURCE_DIR}/game" "${IMMAGINE}")
    file(RELATIVE_PATH GEN_DIR_REL "${CMAKE_SOURCE_DIR}/game" "${GEN_DIR}")
    add_custom_command(
        OUTPUT ${GEN_FILES}
        COMMAND ${CMAKE_COMMAND} -E make_directory "${GEN_DIR}"
        COMMAND ${CMAKE_COMMAND} -E env "AMIGARECOMP_IMMEDIATI=${CMAKE_SOURCE_DIR}/game/${IMMEDIATI}"
                $<TARGET_FILE:AmigaRecomp> "${IMMAGINE_REL}" --game "${TOML}" --output-dir "${GEN_DIR_REL}"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}/game"
        DEPENDS AmigaRecomp "${IMMAGINE}" "${CMAKE_SOURCE_DIR}/game/${TOML}"
                "${CMAKE_SOURCE_DIR}/game/${IMMEDIATI}" "${CMAKE_SOURCE_DIR}/game/${SCOPERTE}"
        COMMENT "AmigaRecomp: 68000 -> C (${V})"
        VERBATIM)
    add_custom_command(
        OUTPUT "${GEN_DIR}/immagine_crc.h"
        COMMAND Python3::Interpreter "${CMAKE_SOURCE_DIR}/tools/crc_immagine.py"
                "${IMMAGINE}" "${GEN_DIR}/immagine_crc.h"
        DEPENDS "${IMMAGINE}" "${CMAKE_SOURCE_DIR}/tools/crc_immagine.py"
        COMMENT "CRC dell'immagine (${V})"
        VERBATIM)

    add_library(codice_${V} STATIC ${GEN_FILES} "${GEN_DIR}/immagine_crc.h"
                amigarecomp/runner/amiga_codice_versione.c)
    target_compile_definitions(codice_${V} PRIVATE "AMIGA_CODICE_NOME=\"${V}\"")
    target_include_directories(codice_${V} PRIVATE ${LIONHEART_INCLUDE_GIOCO} "${GEN_DIR}")
    # il gioco deve girare in tempo reale anche nelle build di sviluppo
    set_source_files_properties(${GEN_FILES} PROPERTIES COMPILE_OPTIONS "-w;-O1")

    set(USCITA "${CMAKE_BINARY_DIR}/libcodice_${V}_rinominata.a")
    add_custom_command(
        OUTPUT "${USCITA}"
        COMMAND ${CMAKE_COMMAND} "-DNM=${LIONHEART_NM}" "-DOBJCOPY=${LIONHEART_OBJCOPY}"
                "-DENTRATA=$<TARGET_FILE:codice_${V}>" "-DUSCITA=${USCITA}" "-DPREFISSO=${V}_"
                -P "${CMAKE_SOURCE_DIR}/tools/rinomina_simboli.cmake"
        DEPENDS codice_${V} "${CMAKE_SOURCE_DIR}/tools/rinomina_simboli.cmake"
        COMMENT "simboli della versione ${V} con il prefisso ${V}_"
        VERBATIM)
    add_custom_target(codice_${V}_rinominato DEPENDS "${USCITA}")
    set_property(GLOBAL APPEND PROPERTY LIONHEART_VERSIONI ${V})
endfunction()

lionheart_codice(lionheart "${LIONHEART_IMAGE}" game.toml immediati_lionheart.txt funzioni_scoperte.toml)

# l'elenco delle versioni compilate, per il runner
get_property(LIONHEART_VERSIONI GLOBAL PROPERTY LIONHEART_VERSIONI)
set(CODICI_C "/* generato da CMakeLists.txt: le versioni del gioco in questo eseguibile */\n#include \"amiga_codice.h\"\n")
set(CODICI_ELENCO "")
foreach(v ${LIONHEART_VERSIONI})
    string(APPEND CODICI_C "extern const amiga_codice_t ${v}_amiga_codice;\n")
    string(APPEND CODICI_ELENCO "&${v}_amiga_codice, ")
endforeach()
string(APPEND CODICI_C "const amiga_codice_t *const g_amiga_codici[] = { ${CODICI_ELENCO}0 };\n")
file(WRITE "${CMAKE_BINARY_DIR}/codici_versioni.c.nuovo" "${CODICI_C}")
configure_file("${CMAKE_BINARY_DIR}/codici_versioni.c.nuovo" "${CMAKE_BINARY_DIR}/codici_versioni.c" COPYONLY)

add_executable(LionheartRecomp
    amigarecomp/runner/amiga_glue.c
    amigarecomp/runner/amiga_hw.c
    amigarecomp/runner/amiga_cia.c
    amigarecomp/runner/amiga_floppy.c
    amigarecomp/runner/amiga_debug.c
    amigarecomp/runner/amiga_crash.c
    amigarecomp/runner/amiga_paula.c
    amigarecomp/runner/amiga_video_gl.c
    amigarecomp/runner/amiga_ingressi.c
    amigarecomp/runner/amiga_console.c
    amigarecomp/runner/amiga_menu.c
    amigarecomp/runner/amiga_stato.c
    amigarecomp/runner/amiga_codice.c
    "${CMAKE_BINARY_DIR}/codici_versioni.c"
    game/lionheart.rc
    game/lionheart_spec.c
    game/lionheart_debug.c
    game/lionheart_trucchi.c
    game/lionheart_largo.c
    game/lionheart_cielo.c
    game/lionheart_zoom.c
    game/lionheart_catapulte.c game/lionheart_catene.c game/lionheart_mine.c
    game/lionheart_kit.c
    game/lionheart_dischi.c
    game/imploder.c
    game/lionheart_sistema.c
    ${INTERPRETE_SOURCES})
target_include_directories(LionheartRecomp PRIVATE ${LIONHEART_INCLUDE_GIOCO}
    external/recomp-ui/src "${LIONHEART_SDL2_DIR}/include")
target_link_directories(LionheartRecomp PRIVATE "${LIONHEART_SDL2_DIR}/lib/x64")
foreach(v ${LIONHEART_VERSIONI})
    add_dependencies(LionheartRecomp codice_${v}_rinominato)
    target_link_libraries(LionheartRecomp PRIVATE "${CMAKE_BINARY_DIR}/libcodice_${v}_rinominata.a")
endforeach()
target_link_libraries(LionheartRecomp PRIVATE SDL2 opengl32)
# il gancio di istruzione di Musashi serve all'interprete (lionheart_musashi.c)
target_compile_definitions(LionheartRecomp PRIVATE "M68K_INSTRUCTION_HOOK=M68K_OPT_ON")
if(MINGW OR CMAKE_C_COMPILER_ID STREQUAL "Clang")
    target_link_options(LionheartRecomp PRIVATE -static-libstdc++ -static-libgcc
                        "-Wl,-Bstatic" -lc++ -lunwind "-Wl,-Bdynamic"
                        $<$<CONFIG:Release>:-s>)
endif()
add_custom_command(TARGET LionheartRecomp POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${LIONHEART_SDL2_DIR}/lib/x64/SDL2.dll" "$<TARGET_FILE_DIR:LionheartRecomp>")
# l'immagine gia' pronta accanto all'eseguibile (le prove)
add_custom_target(LionheartRecomp_immagine ALL
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${LIONHEART_IMAGE}" "$<TARGET_FILE_DIR:LionheartRecomp>/lionheart_mem.bin"
    DEPENDS LionheartRecomp immagine_dai_dischi
    COMMENT "immagine della memoria accanto all'eseguibile")

set_source_files_properties(amigarecomp/runner/amiga_hw.c amigarecomp/runner/amiga_glue.c
    PROPERTIES COMPILE_OPTIONS "-O2")

# Il launcher recomp-ui (sottomodulo external/recomp-ui, ramo amiga).
if(LIONHEART_LAUNCHER)
    set(RECOMP_UI_SDL3 OFF CACHE BOOL "" FORCE)
    if(NOT DEFINED RECOMP_UI_ENABLE_MODS)
        set(RECOMP_UI_ENABLE_MODS ON CACHE BOOL "" FORCE)
    endif()
    include("${CMAKE_SOURCE_DIR}/external/recomp-ui/recomp_ui.cmake")
    recomp_target_launcher_ui(LionheartRecomp CONSOLE amiga)
    target_include_directories(LionheartRecomp PRIVATE "${CMAKE_SOURCE_DIR}/external/recomp-ui/src")
    get_target_property(LIONHEART_SORGENTI LionheartRecomp SOURCES)
    foreach(f ${LIONHEART_SORGENTI})
        if(f MATCHES "(launcher_model\.c|launcher_binds\.c|launcher_imgui\.cpp|amiga_glue\.c)$")
            set_property(SOURCE "${f}" APPEND PROPERTY COMPILE_OPTIONS
                         -include "${CMAKE_SOURCE_DIR}/game/lionheart_profilo.h")
        endif()
    endforeach()
endif()
