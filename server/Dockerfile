# Khoj dashboard server: a static Go binary on a distroless base image.
#
#   docker build -t khoj-server --build-arg VERSION=0.1.0 .
#   docker run -d -p 8080:8080 -v khoj-data:/data khoj-server
#
# Base images are pinned by digest; update them together with go.mod.

FROM golang:1.27.5-alpine@sha256:8a75a689dd0c842764e6df05ff6d8a06fd2c2824f3668352f747bef28e6b39fa AS build
WORKDIR /src
COPY go.mod go.sum ./
RUN go mod download && go mod verify
COPY . .
ARG VERSION=dev
RUN CGO_ENABLED=0 go build -trimpath -ldflags "-s -w -X main.version=${VERSION}" \
      -o /out/khoj-server ./cmd/khoj-server \
 && mkdir -p /out/data

FROM gcr.io/distroless/static-debian13:nonroot@sha256:8ce6dd87e9823c5b48dcfb2c8604714ccb351ce59607327bcc4957448da279b5
COPY --from=build /out/khoj-server /usr/local/bin/khoj-server
# A fresh named volume copies this directory, including its owner.
COPY --from=build --chown=65532:65532 /out/data /data
ENV KHOJ_DATA_DIR=/data \
    KHOJ_LISTEN=:8080
USER 65532:65532
VOLUME ["/data"]
EXPOSE 8080
HEALTHCHECK --interval=30s --timeout=5s --start-period=10s --retries=3 \
  CMD ["/usr/local/bin/khoj-server", "healthcheck"]
ENTRYPOINT ["/usr/local/bin/khoj-server"]
CMD ["serve"]
