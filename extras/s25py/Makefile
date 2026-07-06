S25BASE_DIR := $(realpath ${CURDIR}/../..)
CMAKE_BUILD_TYPE ?= Release
BUILD_DIR = build_$(CMAKE_BUILD_TYPE)
PYTHON3_SUFFIX := $(shell python3-config --extension-suffix)
S25PY_LIB := ${BUILD_DIR}/lib/libS25Py${PYTHON3_SUFFIX}

${BUILD_DIR}/CMakeCache.txt: ${S25BASE_DIR}/extras/s25py/CMakeLists.txt
	mkdir -p ${BUILD_DIR}
	cd ${BUILD_DIR} && cmake -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE} ${S25BASE_DIR}

${S25PY_LIB}: ${BUILD_DIR}/CMakeCache.txt
	make -j$(nproc) -C ${BUILD_DIR} s25py

.PHONY: build clean train_build_location

build: ${BUILD_DIR}/CMakeCache.txt
	make -j$(nproc) -C ${BUILD_DIR} s25py

clean:
	rm -rf ${BUILD_DIR}

train_build_location: ${S25PY_LIB} ${BUILD_DIR}/share/s25rttr/RTTR
	PYTHONPATH=${BUILD_DIR}/lib:$$PYTHONPATH RTTR_PREFIX_DIR=${BUILD_DIR} python3 train_build_location.py

s25rttr_20250611-e6663858b7e702fef31bb66f18cd94d5c92ce49b-linux.x86_64.tar.bz2:
	@wget https://www.siedler25.org/uploads/nightly/s25rttr_20250611-e6663858b7e702fef31bb66f18cd94d5c92ce49b-linux.x86_64.tar.bz2

${BUILD_DIR}/share/s25rttr/RTTR: s25rttr_20250611-e6663858b7e702fef31bb66f18cd94d5c92ce49b-linux.x86_64.tar.bz2
	@mkdir -p ${BUILD_DIR}/share/s25rttr/RTTR
	@tar -xjf s25rttr_20250611-e6663858b7e702fef31bb66f18cd94d5c92ce49b-linux.x86_64.tar.bz2 --strip-components=4 -C ${BUILD_DIR}/share/s25rttr/RTTR s25rttr_20250611/share/s25rttr/RTTR
