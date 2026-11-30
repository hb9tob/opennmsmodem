# Checks that the given static libraries never reference the C library allocator.
#
# Usage: cmake -DNM=<nm> -DLIBS=<lib1;lib2;...> -P check_no_alloc.cmake
#
# libmodemcommon, libmodemhf, libmodemfm and libmodemnetwork request every block of memory through the opennmsmodem_allocator that
# the program installs, and every file and name lookup is done by the program, so none of them may leave one of these
# C library functions undefined.
set(FORBIDDEN malloc calloc realloc free strdup strndup aligned_alloc posix_memalign memalign reallocarray asprintf vasprintf getline getdelim)
# Files and name resolution belong to the program too: the libraries receive their results.
list(APPEND FORBIDDEN fopen fdopen freopen opendir scandir getaddrinfo getnameinfo)
set(FAILED FALSE)
foreach(lib IN LISTS LIBS)
    execute_process(COMMAND ${NM} -u ${lib} OUTPUT_VARIABLE undefined RESULT_VARIABLE rc ERROR_QUIET)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "nm failed on ${lib}")
    endif()
    foreach(sym IN LISTS FORBIDDEN)
        if(undefined MATCHES "[ \t]U[ \t]+${sym}(@[A-Za-z0-9_.]+)?[ \t]*\n")
            message(SEND_ERROR "${lib} references the C library allocator function ${sym}")
            set(FAILED TRUE)
        endif()
    endforeach()
endforeach()
if(FAILED)
    message(FATAL_ERROR "the libraries must request memory through the installed opennmsmodem_allocator only")
endif()
