# Runs one UI script in an empty folder, so files from an earlier run cannot change the result.
cmake_minimum_required(VERSION 3.24)
file(REMOVE_RECURSE ${FOLDER})
file(MAKE_DIRECTORY ${FOLDER})
execute_process(COMMAND ${REPLAY} ${SCRIPT} WORKING_DIRECTORY ${FOLDER} COMMAND_ERROR_IS_FATAL ANY)
