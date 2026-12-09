# syntax=docker/dockerfile:1
FROM debian:bookworm-slim AS build

RUN apt-get update \
 && apt-get install -y --no-install-recommends g++ ca-certificates \
 && rm -rf /var/lib/apt/lists/*

WORKDIR /src
COPY solver ./solver
COPY server ./server
COPY web ./web

RUN g++ -O2 -std=c++17 -Wall -Wextra -I solver/include \
        server/gsb_server.cpp solver/src/gsb_tracer.cpp -o /out/gsb_server \
 && g++ -O2 -std=c++17 -I solver/include \
        solver/examples/gsb_cli.cpp solver/src/gsb_tracer.cpp -o /out/gsb_cli

RUN /out/gsb_cli --left 0.6 --right 0.9 --disp 0.01 --target 0.1 --end 1.1

FROM debian:bookworm-slim

RUN apt-get update \
 && apt-get install -y --no-install-recommends libstdc++6 curl \
 && rm -rf /var/lib/apt/lists/*

WORKDIR /app
COPY --from=build /out/gsb_server /app/gsb_server
COPY --from=build /out/gsb_cli /app/gsb_cli
COPY web/public /app/public

ENV GSB_PORT=8080
EXPOSE 8080

# 单核即可满足 0.5 s 求解预算；限制容器 CPU 见 docker-compose.yml。
CMD ["sh", "-c", "exec /app/gsb_server --port ${GSB_PORT} --static /app/public"]
