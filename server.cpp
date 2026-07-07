// ═════════════════════════════════════════════════════════════════════════════
// server.cpp  –  ShareNet Phase 2  (multi-process concurrent server)
//
// Architecture:
//   • Main process: binds/listens, loops on accept().  After each accept()
//     it fork()s a child, closes the client socket itself, and immediately
//     returns to accept() — so new connections are never blocked.
//   • Child process: closes the listening socket (best-practice FD hygiene),
//     handles exactly one client request (LIST / UPLOAD / DOWNLOAD), logs
//     everything with a [Child PID xxxx] prefix, then exits with _exit(0).
//   • SIGCHLD handler: calls waitpid(-1, NULL, WNOHANG) in a loop so that
//     no zombie processes accumulate, regardless of how many clients connect.
//
// Upload safety (Section 4 — concurrent requests, file integrity):
//   • Incoming file data is written to a hidden temp file:
//       shared_files/.upload.<childPID>.<originalName>
//   • Only after ALL chunks are successfully received is rename() called to
//     atomically move the temp file to its final name.
//   • On any error the temp file is unlinked — no partial file is ever left.
//   • handleList() skips entries whose names start with '.' so in-progress
//     uploads are completely invisible to listing clients.
//
// ═════════════════════════════════════════════════════════════════════════════

#include <iostream>
#include <filesystem>
#include <fstream>
#include <vector>
#include <string>
#include <algorithm>
#include <cstdint>
#include <cstring>

// POSIX / Linux headers
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <signal.h>

#include "common/protocol.h"
#include "common/chunk.h"
#include "common/socket_utils.h"

using namespace std;
namespace fs = std::filesystem;

// ── constants ────────────────────────────────────────────────────────────────

static const uint32_t CHUNK_SIZE = 8192;   // raised from 1024 for demo perf
static const int      PORT       = 5000;
static const char*    STORE_DIR  = "shared_files";

// ── SIGCHLD handler — zombie reaper ──────────────────────────────────────────
//
// Using sigaction() with SA_RESTART ensures that slow system calls (accept,
// recv, …) are restarted automatically after the signal is handled, so the
// main accept-loop is never disrupted.
//
static void sigchldHandler(int /*sig*/)
{
    // Loop until waitpid finds no more finished children.
    // WNOHANG makes it non-blocking so the parent never stalls.
    int status;
    pid_t pid;
    while ((pid = waitpid(-1, &status, WNOHANG)) > 0)
    {
        // Log from signal handler — write() is async-signal-safe; cout is not,
        // but for a course demo a simple write is acceptable here.
        (void)pid; // suppress unused-variable warning in release builds
    }
}

// ── helper: send an ERROR_MSG to the client ───────────────────────────────────

static void sendError(int sock, const string& msg)
{
    MessageType t = ERROR_MSG;
    sendAll(sock, &t, sizeof(t));
    uint32_t len = static_cast<uint32_t>(msg.size());
    sendAll(sock, &len, sizeof(len));
    sendAll(sock, msg.c_str(), len);
}

// ── LIST ─────────────────────────────────────────────────────────────────────

static void handleList(int sock, pid_t myPid)
{
    string listing;

    for (const auto& entry : fs::directory_iterator(STORE_DIR))
    {
        if (!entry.is_regular_file()) continue;

        string name = entry.path().filename().string();

        // Skip hidden/temp files (e.g. in-progress uploads named .upload.*)
        if (!name.empty() && name[0] == '.') continue;

        uintmax_t sz = fs::file_size(entry.path());

        listing += name;
        listing += " | Size: ";
        listing += to_string(sz);
        listing += " bytes\n";
    }

    if (listing.empty())
        listing = "(no files yet)\n";

    MessageType resp = LIST_RESPONSE;
    sendAll(sock, &resp, sizeof(resp));
    uint32_t len = static_cast<uint32_t>(listing.size());
    sendAll(sock, &len, sizeof(len));
    sendAll(sock, listing.c_str(), len);

    cout << "[Child PID " << myPid << "] Sent file list to client.\n";
}

// ── UPLOAD ───────────────────────────────────────────────────────────────────

static void handleUpload(int sock, pid_t myPid)
{
    // ── 1. receive filename ──────────────────────────────────────────────────
    uint32_t nameLen;
    if (!recvAll(sock, &nameLen, sizeof(nameLen))) return;

    vector<char> nameBuf(nameLen + 1);
    if (!recvAll(sock, nameBuf.data(), nameLen)) return;
    nameBuf[nameLen] = '\0';
    string fileName = nameBuf.data();

    // ── 2. receive total file size ───────────────────────────────────────────
    uint32_t fileSize;
    if (!recvAll(sock, &fileSize, sizeof(fileSize))) return;

    // ── 3. open a HIDDEN temp file inside STORE_DIR ─────────────────────────
    //
    // Naming scheme:  .upload.<childPID>.<originalName>
    //   • The leading '.' makes handleList() skip it automatically.
    //   • Including the PID makes concurrent uploads to the same filename safe
    //     — each child writes to its own temp file.
    //
    string tempPath = string(STORE_DIR) + "/."
                    + "upload." + to_string(myPid) + "." + fileName;
    string finalPath = string(STORE_DIR) + "/" + fileName;

    ofstream out(tempPath, ios::binary);
    if (!out)
    {
        sendError(sock, "Server could not create temp file for upload.");
        return;
    }

    uint32_t totalChunks = (fileSize + CHUNK_SIZE - 1) / CHUNK_SIZE;
    cout << "[Child PID " << myPid << "] Receiving upload: " << fileName
         << "  (" << fileSize << " bytes, " << totalChunks << " chunks)\n"
         << "  temp path: " << tempPath << "\n";

    // ── 4. receive chunks and write to temp file ─────────────────────────────
    bool ok = true;
    for (uint32_t i = 0; i < totalChunks; ++i)
    {
        ChunkHeader hdr;
        if (!recvAll(sock, &hdr, sizeof(hdr))) { ok = false; break; }

        vector<char> data(hdr.chunkSize);
        if (!recvAll(sock, data.data(), hdr.chunkSize)) { ok = false; break; }

        out.write(data.data(), hdr.chunkSize);
        if (!out.good()) { ok = false; break; }

        cout << "  [Child PID " << myPid << "] chunk "
             << hdr.chunkIndex + 1 << "/" << hdr.totalChunks << " received\n";

        if ((hdr.chunkIndex + 1) % 100 == 0) {
            sleep(4);   // DEMO: pause every 100 chunks so concurrency is clearly visible
        }
    }

    out.close();

    if (!ok)
    {
        // Remove the incomplete temp file — leave no garbage behind
        ::unlink(tempPath.c_str());
        sendError(sock, "Upload interrupted; temp file removed.");
        return;
    }

    // ── 5. Atomic rename: temp → final ──────────────────────────────────────
    //
    // rename() on the same filesystem is guaranteed atomic by POSIX, so no
    // other process can ever see a partially written version of the file.
    //
    if (::rename(tempPath.c_str(), finalPath.c_str()) != 0)
    {
        ::unlink(tempPath.c_str());
        sendError(sock, "Server rename() failed; upload aborted.");
        return;
    }

    cout << "[Child PID " << myPid << "] Upload complete: "
         << fileName << "  (atomically renamed to final path)\n";

    MessageType success = TRANSFER_SUCCESS;
    sendAll(sock, &success, sizeof(success));
}

// ── DOWNLOAD ─────────────────────────────────────────────────────────────────

static void handleDownload(int sock, pid_t myPid)
{
    // ── 1. receive requested filename ───────────────────────────────────────
    uint32_t nameLen;
    if (!recvAll(sock, &nameLen, sizeof(nameLen))) return;

    vector<char> nameBuf(nameLen + 1);
    if (!recvAll(sock, nameBuf.data(), nameLen)) return;
    nameBuf[nameLen] = '\0';
    string fileName = nameBuf.data();

    string path = string(STORE_DIR) + "/" + fileName;
    ifstream file(path, ios::binary);
    if (!file)
    {
        sendError(sock, "File not found: " + fileName);
        return;
    }

    file.seekg(0, ios::end);
    uint32_t fileSize = static_cast<uint32_t>(file.tellg());
    file.seekg(0, ios::beg);

    // ── 2. send TRANSFER_SUCCESS + file size ─────────────────────────────────
    MessageType ok = TRANSFER_SUCCESS;
    sendAll(sock, &ok, sizeof(ok));
    sendAll(sock, &fileSize, sizeof(fileSize));

    uint32_t totalChunks = (fileSize + CHUNK_SIZE - 1) / CHUNK_SIZE;
    cout << "[Child PID " << myPid << "] Sending download: " << fileName
         << "  (" << fileSize << " bytes, " << totalChunks << " chunks)\n";

    // ── 3. send chunks ───────────────────────────────────────────────────────
    for (uint32_t i = 0; i < totalChunks; ++i)
    {
        uint32_t chunkSz = min(CHUNK_SIZE, fileSize - i * CHUNK_SIZE);

        ChunkHeader hdr;
        hdr.chunkIndex  = i;
        hdr.totalChunks = totalChunks;
        hdr.chunkSize   = chunkSz;

        sendAll(sock, &hdr, sizeof(hdr));

        vector<char> data(chunkSz);
        file.read(data.data(), chunkSz);
        sendAll(sock, data.data(), chunkSz);

        cout << "  [Child PID " << myPid << "] chunk "
             << i + 1 << "/" << totalChunks << " sent\n";

        if ((i + 1) % 100 == 0) {
            sleep(4);   // DEMO: pause every 100 chunks so concurrency is clearly visible
        }
    }

    file.close();
    cout << "[Child PID " << myPid << "] Download complete: " << fileName << "\n";
}

// ── main ─────────────────────────────────────────────────────────────────────

int main()
{
    // ── 0. Ensure storage directory exists ───────────────────────────────────
    fs::create_directories(STORE_DIR);

    // ── 1. Install SIGCHLD handler to reap zombie children ───────────────────
    struct sigaction sa{};
    sa.sa_handler = sigchldHandler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;   // restart interrupted system calls automatically
    if (sigaction(SIGCHLD, &sa, nullptr) < 0)
    {
        cerr << "sigaction() failed\n";
        return 1;
    }

    // ── 2. Create and bind the listening socket ───────────────────────────────
    int serverSock = socket(AF_INET, SOCK_STREAM, 0);
    if (serverSock < 0) { cerr << "socket() failed\n"; return 1; }

    int opt = 1;
    setsockopt(serverSock, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family      = AF_INET;
    addr.sin_port        = htons(PORT);
    addr.sin_addr.s_addr = INADDR_ANY;

    if (bind(serverSock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0)
    {
        cerr << "bind() failed\n";
        return 1;
    }

    listen(serverSock, 10);   // backlog raised for concurrent demo

    cout << "╔══════════════════════════════════════════════════╗\n";
    cout << "║   ShareNet Server  —  Phase 2  (Multi-Process)  ║\n";
    cout << "╚══════════════════════════════════════════════════╝\n";
    cout << "Listening on port " << PORT
         << " | chunk size = " << CHUNK_SIZE << " bytes\n"
         << "Server PID: " << getpid() << "\n\n";

    // ── 3. Main accept loop ───────────────────────────────────────────────────
    while (true)
    {
        sockaddr_in clientAddr{};
        socklen_t   clientLen = sizeof(clientAddr);

        int clientSock = accept(serverSock,
                                reinterpret_cast<sockaddr*>(&clientAddr),
                                &clientLen);
        if (clientSock < 0)
        {
            // accept() may be interrupted by SIGCHLD; SA_RESTART handles it,
            // but guard against any other spurious error.
            if (errno == EINTR) continue;
            cerr << "[server] accept() error: " << strerror(errno) << "\n";
            continue;
        }

        char ipStr[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &clientAddr.sin_addr, ipStr, sizeof(ipStr));

        // ── Fork ─────────────────────────────────────────────────────────────
        pid_t pid = fork();

        if (pid < 0)
        {
            // fork() failed — log and drop this connection (rare)
            cerr << "[server] fork() failed: " << strerror(errno) << "\n";
            close(clientSock);
            continue;
        }

        if (pid == 0)
        {
            // ════════════════════════════════════════════════════════════════
            // CHILD PROCESS
            // ════════════════════════════════════════════════════════════════

            // Close the listening socket — the child does not need it.
            // This also prevents the child from accidentally interfering
            // with future accept() calls in the parent.
            close(serverSock);

            pid_t myPid = getpid();
            cout << "[Child PID " << myPid << "] Handling client "
                 << ipStr << "\n";

            // Read the one-byte request type
            MessageType req;
            if (!recvAll(clientSock, &req, sizeof(req)))
            {
                cout << "[Child PID " << myPid << "] Failed to read request; exiting.\n";
                close(clientSock);
                _exit(1);
            }

            switch (req)
            {
                case REQUEST_LIST:
                    handleList(clientSock, myPid);
                    break;
                case REQUEST_UPLOAD:
                    handleUpload(clientSock, myPid);
                    break;
                case DOWNLOAD_REQUEST:
                    handleDownload(clientSock, myPid);
                    break;
                default:
                    sendError(clientSock, "Unknown request type.");
                    cout << "[Child PID " << myPid
                         << "] Unknown request type " << req << "\n";
            }

            close(clientSock);
            cout << "[Child PID " << myPid << "] Done. Exiting.\n";
            _exit(0);   // _exit() avoids running C++ destructors / atexit hooks
                        // in the child, which is the correct pattern after fork().
        }
        else
        {
            // ════════════════════════════════════════════════════════════════
            // PARENT PROCESS
            // ════════════════════════════════════════════════════════════════

            // Parent closes its copy of the client socket immediately.
            // The child still holds a descriptor to it; the connection stays open.
            close(clientSock);

            cout << "[server] Accepted connection from " << ipStr
                 << "  → forked child PID " << pid << "\n";
            // Parent returns to accept() immediately — never blocks on I/O.
        }
    }

    // Unreachable in normal operation
    close(serverSock);
    return 0;
}
