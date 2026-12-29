# Copyright (c) 2026 Project CHIP Authors
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

FROM ubuntu:26.04
LABEL org.opencontainers.image.source=https://github.com/project-chip/connectedhomeip

RUN set -eux \
    && apt-get update \
    && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        build-essential \
        ca-certificates \
        ccache \
        cmake \
        curl \
        device-tree-compiler \
        file \
        git \
        gnu-which \
        gperf \
        libssl-dev \
        ninja-build \
        pkg-config \
        python3-dev \
        python3-venv \
        wget \
        xz-utils \
    && apt-get clean \
    && rm -rf /var/lib/apt/lists/*

ARG ZEPHYR_SDK_VERSION=1.0.1
ARG ZEPHYR_SDK_SHA256=ca9bc0ff66fafca1dac9d592a36d953cf16d096a9d09b1c0357f021cf9f6a7eb
ENV ZEPHYR_SDK_INSTALL_DIR=/opt/zephyr-sdk-${ZEPHYR_SDK_VERSION}

# Add -l to the setup.sh command below when LLVM builds are supported.
RUN set -eux \
    && wget -q -O /tmp/zephyr-sdk.tar.xz \
        "https://github.com/zephyrproject-rtos/sdk-ng/releases/download/v${ZEPHYR_SDK_VERSION}/zephyr-sdk-${ZEPHYR_SDK_VERSION}_linux-x86_64_minimal.tar.xz" \
    && echo "${ZEPHYR_SDK_SHA256}  /tmp/zephyr-sdk.tar.xz" | sha256sum -c - \
    && tar -xJf /tmp/zephyr-sdk.tar.xz -C /opt \
    && cd "${ZEPHYR_SDK_INSTALL_DIR}" \
    && ./setup.sh -t arm-zephyr-eabi \
    && (cd hosttools && ./zephyr-sdk-x86_64-hosttools-standalone-0.10.sh -y -d .) \
    && rm hosttools/zephyr-sdk-x86_64-hosttools-standalone-0.10.sh /tmp/zephyr-sdk.tar.xz

ENV VIRTUAL_ENV=/opt/zephyr-venv \
    PYTHONDONTWRITEBYTECODE=1
ENV PATH="${VIRTUAL_ENV}/bin:${PATH}"

ARG WEST_VERSION=1.4.0
RUN set -eux \
    && /usr/bin/python3 -m venv "${VIRTUAL_ENV}" \
    && "${VIRTUAL_ENV}/bin/python3" -m pip install --no-cache-dir --no-compile "west==${WEST_VERSION}" \
    && find "${VIRTUAL_ENV}" -type f -name '*.pyc' -delete

ARG ZEPHYR_VERSION=v4.5.0
ENV ZEPHYR_BASE=/opt/zephyrproject/zephyr
WORKDIR /opt/zephyrproject

RUN set -eux \
    && git clone --depth 1 --branch "${ZEPHYR_VERSION}" https://github.com/zephyrproject-rtos/zephyr.git zephyr \
    && west init -l zephyr \
    && west config manifest.project-filter -- '-.*,-matter,+hal_silabs,+hal_nxp,+hostap,+picolibc,+mbedtls,+cmsis,+cmsis_6,+tf-psa-crypto,+openthread,+mcuboot' \
    && west update -o=--depth=1 -n \
    && west packages pip --install -- --no-cache-dir --no-compile "west==${WEST_VERSION}"

# i.MX boot firmware is not needed for Silicon Labs or RW612 builds and requires accepting terms and conditions before download.
RUN west blobs fetch --allow-regex '^(?!imx-boot-firmware/).*'

# Use the GN revision in Pigweed's cipd_setup/pigweed.json for its build files.
ARG GN_REVISION=3fef1f00031be0d3505e5338ca671ea3752e6fd8
RUN set -eux \
    && curl --fail --location --retry 3 --output /tmp/gn.zip \
        "https://chrome-infra-packages.appspot.com/dl/gn/gn/linux-amd64/+/git_revision:${GN_REVISION}" \
    && mkdir -p /opt/gn \
    && python3 -m zipfile -e /tmp/gn.zip /opt/gn \
    && chmod 0755 /opt/gn/gn \
    && rm /tmp/gn.zip

ENV PATH="/opt/gn:${PATH}"
