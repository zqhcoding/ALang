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
NET_CMAKE_ARGS="${NET_CMAKE_ARGS} $BUILD_TYPE $DEBUG $DEBUG_LOG_OUT"
if [ "${ENABLE_LIBHV_LOG}" = "1" ]; then
  NET_CMAKE_ARGS="${NET_CMAKE_ARGS} -DENABLE_LIBHV_LOG=ON"
fi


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
# Ensure libhv is built before cmake (needed by net/ module)
DEPS_DIR="${SCRIPT_PATH}/deps/libhv"
if [ ! -d "${DEPS_DIR}/include/hv" ]; then
  echo "libhv not found, building from source..."
  TMP_DIR=$(mktemp -d)
  git clone https://github.com/ithewei/libhv.git --depth=1 "${TMP_DIR}/libhv"
  mkdir -p "${TMP_DIR}/libhv/build"
  cd "${TMP_DIR}/libhv/build"
  cmake .. -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON
  make -j$(nproc)
  make install DESTDIR="${TMP_DIR}/install"
  mkdir -p "${DEPS_DIR}/include" "${DEPS_DIR}/lib"
  cp -r "${TMP_DIR}/install/usr/local/include/hv" "${DEPS_DIR}/include/"
  cp "${TMP_DIR}/install/usr/local/lib/libhv.so" "${DEPS_DIR}/lib/"
  cp "${TMP_DIR}/install/usr/local/lib/libhv.a" "${DEPS_DIR}/lib/"
  rm -rf "${TMP_DIR}"
  echo "libhv built and installed to ${DEPS_DIR}"
fi
cd $SCRIPT_PATH

cd $BUILD_DIR
if [[ $INC_BUILD != 1 ]]; then
    rm $BUILD_DIR/* -rf
    cmake $LANG_PATH $LANG_CMAKE_ARGS $PY_CMAKE_ARGS $NET_CMAKE_ARGS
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
# Install net module to test directories
##################################################
echo "=============================="
echo "Install net module to test directories:"
cp "${BUILD_DIR}/net/libnet.so" "${SCRIPT_PATH}/net/libnet.so"
ln -sf libnet.so "${SCRIPT_PATH}/net/net.so"
cp "${BUILD_DIR}/net/libnet.so" "${SCRIPT_PATH}/tests/coroutine/libnet.so"
ln -sf libnet.so "${SCRIPT_PATH}/tests/coroutine/net.so"
cp "${BUILD_DIR}/net/libnet.so" "${SCRIPT_PATH}/tests/net/libnet.so"
ln -sf libnet.so "${SCRIPT_PATH}/tests/net/net.so"
echo "=============================="


##################################################
# Collect artifacts into ./output/
##################################################
OUTPUT_DIR="${CURRENT_PATH}/output"
mkdir -p "${OUTPUT_DIR}/bin" "${OUTPUT_DIR}/lib"

# Copy alang binary
cp "${BUILD_DIR}/lang/alang" "${OUTPUT_DIR}/bin/alang"

# Copy native modules + libhv dependency
cp "${BUILD_DIR}/net/libnet.so" "${OUTPUT_DIR}/lib/libnet.so"
cp "${SCRIPT_PATH}/deps/libhv/lib/libhv.so" "${OUTPUT_DIR}/lib/libhv.so"

# Copy install script
cp "${SCRIPT_PATH}/install.sh" "${OUTPUT_DIR}/install.sh"

echo "=============================="
echo "Artifacts collected to ${OUTPUT_DIR}/"
echo "  ${OUTPUT_DIR}/bin/alang"
echo "  ${OUTPUT_DIR}/lib/libnet.so"
echo "  ${OUTPUT_DIR}/lib/libhv.so"
echo "  ${OUTPUT_DIR}/install.sh"
echo "=============================="