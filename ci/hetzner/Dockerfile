FROM debian:bookworm-slim@sha256:8fc23199a66929a35c183c2592c022cd5a99f07fd512fc0e1b9cee4b7329fe2c
RUN apt-get update && apt-get install -y --no-install-recommends \
    bash brotli build-essential ca-certificates curl git libicu72 libssl3 \
    libkrb5-3 liblttng-ust1 procps python3 python3-venv unzip zlib1g-dev \
    && rm -rf /var/lib/apt/lists/* \
    && useradd --create-home --uid 10001 runner
USER runner
WORKDIR /home/runner
RUN mkdir actions && cd actions \
    && curl -fsSL --retry 3 -o runner.tar.gz https://github.com/actions/runner/releases/download/v2.339.1/actions-runner-linux-x64-2.339.1.tar.gz \
    && echo '54f810059f43463d2caf9d57fec2fc04fab8f57fd207c6d77be57ff7f07ba11f  runner.tar.gz' | sha256sum -c - \
    && tar xzf runner.tar.gz && rm runner.tar.gz \
    && ./bin/Runner.Listener --version
WORKDIR /home/runner/actions
ENTRYPOINT ["./run.sh"]
