# docker build -t lsw3-tester firmware/tester
FROM python:3.12-slim@sha256:df5f432ededef71dda688441d1e57f631b2427541ac6cce5cf65da41745d3f76
RUN apt-get update && apt-get install -y --no-install-recommends g++ git libc6-dev && rm -rf /var/lib/apt/lists/*
RUN pip install --no-cache-dir unicorn==2.1.1 pyyaml==6.0.2 pymodbus==3.16.3 pysolarmanv5==3.0.6
