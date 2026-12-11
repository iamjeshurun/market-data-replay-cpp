# Linux build environment (SPEC-05 stack: C++20, CMake, GoogleTest; Python 3.12 for the reference).
FROM gcc:14
RUN apt-get update && apt-get install -y --no-install-recommends cmake python3 && rm -rf /var/lib/apt/lists/*
WORKDIR /src
