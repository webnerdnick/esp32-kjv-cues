# Portable suggestion-engine core. Built as an ESP-IDF component here, and as
# plain sources by firmware/host_test/run.sh for PC tests.
idf_component_register(
    SRCS "bible_data.cpp" "text.cpp" "refs.cpp" "match.cpp" "engine.cpp"
    INCLUDE_DIRS "include"
)
