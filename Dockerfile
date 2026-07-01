FROM ubuntu:22.04

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y \
    build-essential \
    cmake \
    libsfml-dev \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /app
COPY . .

RUN make all

# Since there are multiple processes, CMD is just a placeholder.
# The user is expected to run run.sh to launch the processes.
CMD ["/bin/bash"]
