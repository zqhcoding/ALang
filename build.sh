#!/bin/bash
set -e


##################################################
# Process build options
##################################################
usage()
{
  echo "Usage:"
  echo "bash build.sh [-D] [-d [lexer,parser,compiler,vm,tensor,ops,runtime,py]] [-i] [-h] [-L]"
  echo ""
  echo "Options:"
  echo "    -d Enable log print of modules, separated by comma(eg. -d parser,compiler),"
  echo "       default off"
  echo "    -h Print usage"
  echo "    -i Enable increment building, default off"
  echo "    -D Debug version (O0 + debug symbols), default Release version (O3)"
  echo "    -r Enable run tensor, default off"
  echo "    -L Enable libhv file logging (libhv.YYYYMMDD.log), default off"
}

default_options()
{
    export RUN_TENSOR="-DENABLE_RUN_TENSOR=off"
    export BUILD_TYPE="-DCMAKE_BUILD_TYPE=Release"
}

process_options()
{
    while getopts 'Dd:hirL' OPT; do
        case $OPT in
            D)
                # Debug version or not.
                # -D
                export DEBUG="-DDEBUG=on"
                export BUILD_TYPE="-DCMAKE_BUILD_TYPE=Debug";;
            d)
                # Enable log out for modules.
                # -d lexer,parser,compiler,vm,ir,rt,py
                OPTARGS=(${OPTARG//,/ })
                for ARG in ${OPTARGS[@]}
                do
                    export DEBUG_LOG_OUT="$DEBUG_LOG_OUT -DDEBUG_LOG_OUT_$ARG=on"
                done
                ;;
            i) export INC_BUILD=1;;
            r) export RUN_TENSOR="-DENABLE_RUN_TENSOR=on";;
            L) export ENABLE_LIBHV_LOG=1;;
            h)
                usage
                exit 0
                ;;
            ?)
                usage
                exit 1
                ;;
        esac
    done
}

default_options
process_options $@
LANG_CMAKE_ARGS="${LANG_CMAKE_ARGS} $BUILD_TYPE $DEBUG $DEBUG_LOG_OUT $RUN_TENSOR"
PY_CMAKE_ARGS="${PY_CMAKE_ARGS} $BUILD_TYPE $DEBUG $DEBUG_LOG_OUT $RUN_TENSOR"
# ENABLE_LIBHV_LOG env var is exported by -L flag; cmake reads it directly.


##################################################
# Prepare source and build directories
##################################################
CURRENT_PATH=$(pwd)
SCRIPT_PATH=$(cd "$(dirname "$0")" && pwd)

LANG_PATH=$CURRENT_PATH
BUILD_DIR=$CURRENT_PATH/build

# Make sure the build directory exists
make_sure_build_dir()
{
    if [ -d "$1" ]; then
        echo "$1 already exists."
    else
        mkdir -p $1
    fi

    if [ ! -d "$1" ]; then
        echo "error: $1 NOT exists."
        return
    fi
}
make_sure_build_dir $BUILD_DIR


##################################################
# Make alang & py execution and shared library
##################################################
cd $BUILD_DIR
if [[ $INC_BUILD != 1 ]]; then
    rm $BUILD_DIR/* -rf
    cmake $LANG_PATH $LANG_CMAKE_ARGS $PY_CMAKE_ARGS
fi
make


##################################################
# Run essential test
##################################################
# Run alang test
echo "=============================="
echo "Run alang execution test cases:"
echo "# 1/2: ./alang sample/fibonacci_20.al"
$BUILD_DIR/lang/alang $LANG_PATH/lang/sample/fibonacci_20.al
echo "# 2/2: ./alang sample/llm_sample.al"
$BUILD_DIR/lang/alang $LANG_PATH/lang/sample/llm_sample.al
echo "=============================="

# Run apy test
echo "=============================="
echo "Run py test case:"
echo "python check_api.py"
echo "=============================="
export PYTHONPATH=$BUILD_DIR/py:$LANG_PATH/py/python
echo "PYTHONPATH=$PYTHONPATH"
python $LANG_PATH/py/python/check_api.py


##################################################
# Collect artifacts into ./output/
##################################################
OUTPUT_DIR="${CURRENT_PATH}/output"
mkdir -p "${OUTPUT_DIR}/bin" "${OUTPUT_DIR}/lib"

# Copy alang binary
cp "${BUILD_DIR}/lang/alang" "${OUTPUT_DIR}/bin/alang"

# Copy native modules + libhv dependency
cp "${BUILD_DIR}/modules/net/libnet.so" "${OUTPUT_DIR}/lib/libnet.so"
cp "${BUILD_DIR}/modules/re/libre.so" "${OUTPUT_DIR}/lib/libre.so"
cp "${BUILD_DIR}/modules/math/libmath.so" "${OUTPUT_DIR}/lib/libmath.so"
cp "${BUILD_DIR}/modules/fs/libfs.so" "${OUTPUT_DIR}/lib/libfs.so"
cp "${BUILD_DIR}/modules/time/libtime.so" "${OUTPUT_DIR}/lib/libtime.so"
cp "${BUILD_DIR}/modules/os/libos.so" "${OUTPUT_DIR}/lib/libos.so"
cp "${BUILD_DIR}/modules/json/libjson.so" "${OUTPUT_DIR}/lib/libjson.so"

# libhv.so is built by FetchContent
if [ -f "${BUILD_DIR}/lib/libhv.so" ]; then
  cp "${BUILD_DIR}/lib/libhv.so" "${OUTPUT_DIR}/lib/libhv.so"
else
  echo "Warning: libhv.so not found in build tree, skipping copy"
fi

# Fix RPATH for libnet.so so it finds libhv.so alongside at runtime
# The build tree embeds BUILD_RPATH (absolute path); override to $ORIGIN for portability
if command -v patchelf &>/dev/null; then
  patchelf --set-rpath '$ORIGIN' "${OUTPUT_DIR}/lib/libnet.so"
else
  echo "Warning: patchelf not found, libnet.so may not find libhv.so on other systems"
fi

echo "=============================="
echo "Artifacts collected to ${OUTPUT_DIR}/"
echo "  ${OUTPUT_DIR}/bin/alang"
echo "  ${OUTPUT_DIR}/lib/libnet.so"
echo "  ${OUTPUT_DIR}/lib/libhv.so"
echo "  ${OUTPUT_DIR}/lib/libre.so"
echo "  ${OUTPUT_DIR}/lib/libmath.so"
echo "  ${OUTPUT_DIR}/lib/libfs.so"
echo "  ${OUTPUT_DIR}/lib/libtime.so"
echo "  ${OUTPUT_DIR}/lib/libos.so"
echo "  ${OUTPUT_DIR}/lib/libjson.so"
echo "=============================="