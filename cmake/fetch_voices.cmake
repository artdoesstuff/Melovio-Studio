# Downloads Yune's voices from the Wauvio repository to where Studio looks for them:
#   cmake -P cmake/fetch_voices.cmake
# They are not part of this repository because VOICEBANK_EULA.md covers them, not the GPL.
set(WAUVIO_COMMIT 54a435a6f18da9ca02a8e4223f061b2194c28e57) # Wauvio 2.23.0
set(BASE "https://raw.githubusercontent.com/artdoesstuff/Wauvio-CPP/${WAUVIO_COMMIT}/wauvio/vocal")
set(TARGET "${CMAKE_CURRENT_LIST_DIR}/../third_party/wauvio/wauvio/vocal")
set(V2 itsuki koharu reiha yune yune-old)
set(V3 akari itsuki koharu kyouka mio reiha yune yune-old)

function(fetch path)
    file(DOWNLOAD "${BASE}/${path}" "${TARGET}/${path}" STATUS status TLS_VERIFY ON)
    list(GET status 0 code)
    if(NOT code EQUAL 0)
        file(REMOVE "${TARGET}/${path}")
        message(FATAL_ERROR "Could not download ${path}: ${status}")
    endif()
endfunction()

foreach(generation 2 3)
    foreach(voice ${V${generation}})
        fetch("yune-v${generation}/voicebanks/voice-${voice}.wvc")
    endforeach()
    fetch("yune-v${generation}/voicebanks/LICENSE.txt")
endforeach()
message(STATUS "Yune's voices are in ${TARGET}")
