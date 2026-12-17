# ClusterFuzzLite build image (docs/testing.md, "Fuzzing"): the OSS-Fuzz base builder (clang,
# libFuzzer, the sanitizers), pinned by digest, and CMake from its release archive, checked
# against its SHA-256. The fuzz targets are built by build.sh.
FROM gcr.io/oss-fuzz-base/base-builder@sha256:b670ce7c7ebcc9dad6c309e651df73ce124983dc42ec65341f03acdb1e3389f6

ARG CMAKE_VERSION=4.5.1
ARG CMAKE_SHA256=83b71181fb62b4fe8f26067a9321448572e7a43bd04ff6c7f54a24c33698f16d
RUN curl -fsSL -o /tmp/cmake.tar.gz \
      "https://github.com/Kitware/CMake/releases/download/v${CMAKE_VERSION}/cmake-${CMAKE_VERSION}-linux-x86_64.tar.gz" \
 && echo "${CMAKE_SHA256}  /tmp/cmake.tar.gz" | sha256sum -c - \
 && mkdir -p /opt/cmake \
 && tar -xzf /tmp/cmake.tar.gz -C /opt/cmake --strip-components=1 \
 && rm /tmp/cmake.tar.gz
ENV PATH="/opt/cmake/bin:${PATH}"

COPY . $SRC/hem
WORKDIR $SRC/hem
COPY .clusterfuzzlite/build.sh $SRC/
