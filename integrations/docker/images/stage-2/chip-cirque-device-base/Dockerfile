FROM ubuntu:24.04
LABEL org.opencontainers.image.source=https://github.com/project-chip/connectedhomeip

ARG OT_BR_POSIX_CHECKOUT=main

ENV DEBIAN_FRONTEND=noninteractive
ENV PLATFORM=ubuntu
ENV DOCKER=1
ENV OT_BR_POSIX_CHECKOUT=${OT_BR_POSIX_CHECKOUT}

RUN mkdir /app

WORKDIR /app

RUN apt-cache policy

# TODO: Use multi stage build for smaller image size.
# leaseweb seems to be more stable, update it here
RUN sed -i 's|http://archive.ubuntu.com/ubuntu|http://mirror.us.leaseweb.net/ubuntu|g' /etc/apt/sources.list.d/ubuntu.sources
# Retry individual fetches, including the ones made by ot-br-posix bootstrap.
RUN echo 'Acquire::Retries "5";' > /etc/apt/apt.conf.d/80-retries
# The package index and the pool can briefly disagree while a mirror syncs,
# which makes fetches fail with 404. Refresh the index and retry the install.
RUN for attempt in 1 2 3; do \
  apt-get update \
  && apt-get install --no-install-recommends -y \
  avahi-daemon \
  avahi-utils \
  ca-certificates \
  dhcpcd5 \
  gdb \
  git \
  iproute2 \
  libavahi-client3 \
  libcairo2-dev \
  libdbus-1-dev \
  libevent-dev \
  libgif-dev \
  libgirepository1.0-dev \
  libglib2.0-dev \
  libjpeg-dev \
  openssh-server \
  psmisc \
  python3-dev \
  python3-pip \
  python3 \
  sudo \
  tcpdump \
  tshark \
  wireless-tools \
  wpasupplicant \
  && break; \
  if [ "$attempt" = 3 ]; then exit 1; fi; \
  rm -rf /var/lib/apt/lists/*; \
  sleep $((attempt * 15)); \
  done \
  && ln -fs /usr/share/zoneinfo/UTC /etc/localtime \
  && (mkdir ot-br-posix \
      && cd ot-br-posix \
      && git init \
      && git remote add origin https://github.com/openthread/ot-br-posix \
      && git fetch origin $OT_BR_POSIX_CHECKOUT --depth=1 \
      && git reset --hard FETCH_HEAD \
      && git submodule update --init --depth=1 \
      && ./script/bootstrap \
      && OTBR_OPTIONS="-DOT_POSIX_INSTALL_EXTERNAL_ROUTES=ON" ./script/setup)\
  && apt-get purge -y --auto-remove -o APT::AutoRemove::RecommendsImportant=false \
  git psmisc ninja-build cmake wget libreadline-dev libncurses-dev libcpputest-dev \
  libavahi-common-dev libavahi-client-dev libboost-dev libboost-filesystem-dev \
  libboost-system-dev libjsoncpp-dev libnetfilter-queue-dev cmake cpputest doxygen \
  && mkdir -p /etc/wpa_supplicant \
  && echo "ctrl_interface=/run/wpa_supplicant" >> /etc/wpa_supplicant/wpa_supplicant.conf \
  && echo "update_config=1" >> /etc/wpa_supplicant/wpa_supplicant.conf \
  && rm -rf /var/lib/apt/lists/* \
  && pip3 install --break-system-packages --no-cache-dir click==8.0.3 paramiko \
  && mkdir /var/run/sshd \
  && echo 'root:admin' | chpasswd \
  && sed -i 's/#Port 22/Port 2222/' /etc/ssh/sshd_config \
  && sed -i 's/#PermitRootLogin prohibit-password/PermitRootLogin yes/' /etc/ssh/sshd_config \
  && sed 's@session\s*required\s*pam_loginuid.so@session optional pam_loginuid.so@g' -i /etc/pam.d/sshd

COPY CHIPCirqueDaemon.py /bin/CHIPCirqueDaemon.py
COPY entrypoint.sh /opt/entrypoint.sh

WORKDIR /

ENTRYPOINT ["/opt/entrypoint.sh"]

EXPOSE 80
EXPOSE 2222
