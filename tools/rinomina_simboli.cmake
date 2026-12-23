# rinomina_simboli.cmake — mette un prefisso a tutti i simboli definiti in una libreria statica
# (il C generato di una versione, vedi amigarecomp/runner/amiga_codice.h).
#
# cmake -DNM=llvm-nm -DOBJCOPY=llvm-objcopy -DENTRATA=lib.a -DUSCITA=lib_rinominata.a
#       -DPREFISSO=aga_ -P rinomina_simboli.cmake
#
# I simboli usati ma non definiti (il runner: g_cpu, m68k_read16, g_game_spec...) restano com'erano.

execute_process(
    COMMAND "${NM}" --defined-only --extern-only --format=just-symbols "${ENTRATA}"
    OUTPUT_VARIABLE simboli
    RESULT_VARIABLE esito)
if(NOT esito EQUAL 0)
    message(FATAL_ERROR "llvm-nm su ${ENTRATA}: ${esito}")
endif()
string(REPLACE "\n" ";" simboli "${simboli}")
list(REMOVE_DUPLICATES simboli)
set(mappa "")
set(n 0)
foreach(s IN LISTS simboli)
    string(STRIP "${s}" s)
    # le righe vuote e i nomi dei membri dell'archivio ("file.obj:")
    if(s STREQUAL "" OR s MATCHES ":$")
        continue()
    endif()
    string(APPEND mappa "${s} ${PREFISSO}${s}\n")
    math(EXPR n "${n} + 1")
endforeach()
get_filename_component(cartella "${USCITA}" DIRECTORY)
file(WRITE "${cartella}/${PREFISSO}simboli.txt" "${mappa}")
execute_process(
    COMMAND "${OBJCOPY}" "--redefine-syms=${cartella}/${PREFISSO}simboli.txt" "${ENTRATA}" "${USCITA}"
    RESULT_VARIABLE esito)
if(NOT esito EQUAL 0)
    message(FATAL_ERROR "llvm-objcopy su ${ENTRATA}: ${esito}")
endif()
message(STATUS "${PREFISSO}: ${n} simboli rinominati")
