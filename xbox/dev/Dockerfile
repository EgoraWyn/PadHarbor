# PS3 toolchain nightly-2026-12-22 with PSL1GHT 045c225 (2026-12-13).
# Our plugin built with the newer PSL1GHT fc79855 froze the console on load.
FROM debian:trixie-slim
RUN apt-get update -qq && apt-get install -y -qq --no-install-recommends build-essential python3 git curl ca-certificates libgmp-dev libelf-dev zlib1g-dev libssl-dev && rm -rf /var/lib/apt/lists/*
ENV PS3DEV=/usr/local/ps3dev PSL1GHT=/usr/local/ps3dev
ENV PATH=/usr/local/ps3dev/bin:/usr/local/ps3dev/ppu/bin:$PATH
RUN curl -fsSL -o /tc.tgz https://github.com/ps3dev/ps3toolchain/releases/download/nightly-2026-12-22/ps3dev-linux-X64.tar.gz \
 && echo "62d0560a76eaad8345f4f0a95c0657c22c636aa7d52938e26c368340139e470c  /tc.tgz" | sha256sum -c \
 && tar xzf /tc.tgz -C /usr/local && rm /tc.tgz
RUN git clone -q https://github.com/ps3dev/PSL1GHT /p && cd /p && git checkout -q 045c225d176f381cae4484b867ce1f21907c2e86 \
 && mkdir -p $PS3DEV/bin $PS3DEV/ppu/share/prx-stub && make install-ctrl \
 && for t in geohot sprxlinker prxgen generic raw2h fself; do make -C tools/$t && make -C tools/$t install || exit 1; done \
 && make -C ppu install-headers && cp ppu/sprx/common/* $PS3DEV/ppu/share/prx-stub/ \
 && for t in crt sprx/liblv2 sprx/libvsh sprx/libio sprx/libusb librt; do make -C ppu/$t && make -C ppu/$t install || exit 1; done \
 && rm -rf /p
