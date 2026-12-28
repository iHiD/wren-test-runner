ARG VERSION=v0.3.1
ARG ESSENTIALS_VERSION=v0.2.1

# wrenc-worlds is Wren Console built from source with the patches in wrenc-worlds/,
# which report the lines that main.wren runs. bin/run-program.sh uses it, and
# the tests keep the released wrenc. It is built here, so the image has no C compiler.
# Wren Console 0.3.1 predates GCC 14, which turns some of its warnings into errors.
FROM alpine:3.24.4@sha256:f59abe656b692d901e184be3445e084786602108599d2a51d229c0f5a48c71bf AS wrenc-worlds
ARG VERSION
ARG ESSENTIALS_VERSION
RUN apk add --no-cache build-base linux-headers python3 patch
WORKDIR /build
RUN wget -q https://github.com/joshgoebel/wren-console/archive/refs/tags/${VERSION}.tar.gz -O - \
  | tar zxf - --strip-components=1 && \
    mkdir deps/wren-essentials && \
    wget -q https://github.com/joshgoebel/wren-essentials/archive/refs/tags/${ESSENTIALS_VERSION}.tar.gz -O - \
  | tar zxf - --strip-components=1 -C deps/wren-essentials
COPY wrenc-worlds/ /wrenc-worlds/
RUN cp /wrenc-worlds/*.c /wrenc-worlds/*.h deps/wren/src/vm/ && \
    for patch in /wrenc-worlds/*.patch; do patch -p1 < "${patch}" || exit 1; done && \
    python3 util/cli_to_c_string.py && \
    make -C projects/make config=release_64bit -j4 \
      CFLAGS="-Wno-error=implicit-function-declaration -Wno-error=incompatible-pointer-types -Wno-error=int-conversion" && \
    cp bin/wrenc /usr/local/bin/wrenc-worlds

FROM alpine:3.24.4@sha256:f59abe656b692d901e184be3445e084786602108599d2a51d229c0f5a48c71bf
ARG VERSION

RUN apk add --no-cache gcompat jq bash coreutils rsync sed git

WORKDIR /usr/local
RUN wget -q https://github.com/joshgoebel/wren-console/releases/download/${VERSION}/wren-console-${VERSION}-linux.tar.gz -O - \
  | tar zxf -
COPY --from=wrenc-worlds /usr/local/bin/wrenc-worlds /usr/local/bin/wrenc-worlds

WORKDIR /opt/test-runner
COPY package.wren .
RUN wrenc package.wren install
COPY . .
RUN ./bin/post-install.sh
ENTRYPOINT ["/opt/test-runner/bin/run.sh"]
