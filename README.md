# ShareNet 🚀

A lightweight TCP-based file sharing system implemented in C++.

## Overview

ShareNet is a client-server networking project designed to demonstrate low-level socket programming, custom protocols, and reliable data transfer.

## Features

- TCP client/server communication
- Custom protocol definitions
- Chunk based data handling
- Simple build system using Makefile

## Architecture

```
Client
  |
  | TCP Socket
  |
Server
```

## Project Structure

```
ShareNet/
├── client.cpp
├── server.cpp
├── common/
│   ├── socket_utils.h
│   ├── protocol.h
│   └── chunk.h
├── Makefile
└── README.md
```

## Build

Requirements:
- Linux environment
- g++
- make

Build:

```bash
make
```

Run server:

```bash
./server
```

Run client:

```bash
./client
```

## Concepts Demonstrated

- Socket programming
- TCP communication
- Client-server architecture
- Data serialization
- Network protocol design

## Roadmap

- [ ] Multi-client support
- [ ] Authentication
- [ ] Encryption
- [ ] Progress reporting
- [ ] Cross-platform support

## License

MIT
