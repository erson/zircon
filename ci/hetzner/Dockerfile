FROM debian:bookworm-slim@sha256:8fc23199a66929a35c183c2592c022cd5a99f07fd512fc0e1b9cee4b7329fe2c
RUN apt-get update && apt-get install -y --no-install-recommends \
    bash brotli build-essential ca-certificates curl git procps python3 python3-venv zlib1g-dev \
    && rm -rf /var/lib/apt/lists/* \
    && useradd --create-home --uid 10001 builder
COPY --chmod=0555 check.sh /usr/local/bin/zircon-check
USER builder
WORKDIR /home/builder
ENTRYPOINT ["sh", "-ec", "mkdir source && cd source && tar xf - && exec sh /usr/local/bin/zircon-check \"$1\"", "check"]
