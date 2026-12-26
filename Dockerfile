FROM alpine:3.23 AS build
RUN apk add --no-cache build-base linux-headers
WORKDIR /build
COPY Makefile .
COPY include include
COPY src src
RUN make LDFLAGS="-static -lpthread"

FROM scratch
COPY --from=build /build/bin/zircon /zircon
COPY www /www
USER 65534:65534
EXPOSE 8000
ENTRYPOINT ["/zircon", "serve", "--root", "/www", "--bind", "0.0.0.0"]
