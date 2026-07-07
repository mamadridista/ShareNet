// ═════════════════════════════════════════════════════════════════════════════
// client.cpp  –  ShareNet Phase 2
// ═════════════════════════════════════════════════════════════════════════════

#include <iostream>
#include <fstream>
#include <vector>
#include <string>
#include <algorithm>
#include <cstdint>
#include <filesystem>

#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>

#include "common/protocol.h"
#include "common/chunk.h"
#include "common/socket_utils.h"

using namespace std;
namespace fs = std::filesystem;

static const uint32_t CHUNK_SIZE   = 8192;       // must match server
static const int      PORT         = 5000;
static const char*    DEFAULT_IP   = "127.0.0.1";
static const char*    DOWNLOAD_DIR = "downloads";

// ── LIST ─────────────────────────────────────────────────────────────────────

static void requestList(int sock)
{
    MessageType req = REQUEST_LIST;
    sendAll(sock, &req, sizeof(req));

    MessageType resp;
    if (!recvAll(sock, &resp, sizeof(resp)) || resp != LIST_RESPONSE)
    {
        cout << "[client] Unexpected response from server.\n";
        return;
    }

    uint32_t len;
    recvAll(sock, &len, sizeof(len));

    vector<char> buf(len + 1);
    recvAll(sock, buf.data(), len);
    buf[len] = '\0';

    cout << "\n=== Available Files on Server ===\n"
         << buf.data()
         << "=================================\n";
}

// ── UPLOAD ───────────────────────────────────────────────────────────────────

static void uploadFile(int sock)
{
    string fileName;
    cout << "Enter path of file to upload: ";
    cin >> fileName;

    ifstream file(fileName, ios::binary);
    if (!file)
    {
        cout << "[client] Cannot open file: " << fileName << "\n";
        return;
    }

    // Strip directory — server stores only the base name
    string baseName = fileName;
    auto slash = baseName.find_last_of("/\\");
    if (slash != string::npos)
        baseName = baseName.substr(slash + 1);

    file.seekg(0, ios::end);
    uint32_t fileSize = static_cast<uint32_t>(file.tellg());
    file.seekg(0, ios::beg);

    uint32_t totalChunks = (fileSize + CHUNK_SIZE - 1) / CHUNK_SIZE;

    // Send request type
    MessageType req = REQUEST_UPLOAD;
    sendAll(sock, &req, sizeof(req));

    // Send filename
    uint32_t nameLen = static_cast<uint32_t>(baseName.size());
    sendAll(sock, &nameLen, sizeof(nameLen));
    sendAll(sock, baseName.c_str(), nameLen);

    // Send file size
    sendAll(sock, &fileSize, sizeof(fileSize));

    cout << "[client] Uploading " << baseName
         << "  (" << fileSize << " bytes, " << totalChunks << " chunks)...\n";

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

        cout << "  chunk " << i + 1 << "/" << totalChunks << " sent\n";
    }

    file.close();

    MessageType resp;
    recvAll(sock, &resp, sizeof(resp));
    if (resp == TRANSFER_SUCCESS)
        cout << "[client] Upload complete!\n";
    else
        cout << "[client] Upload failed (server returned error).\n";
}

// ── DOWNLOAD ─────────────────────────────────────────────────────────────────

static void downloadFile(int sock)
{
    string fileName;
    cout << "Enter the name of the file to download: ";
    cin >> fileName;

    MessageType req = DOWNLOAD_REQUEST;
    sendAll(sock, &req, sizeof(req));

    uint32_t nameLen = static_cast<uint32_t>(fileName.size());
    sendAll(sock, &nameLen, sizeof(nameLen));
    sendAll(sock, fileName.c_str(), nameLen);

    // Check server response
    MessageType resp;
    recvAll(sock, &resp, sizeof(resp));

    if (resp == ERROR_MSG)
    {
        uint32_t len;
        recvAll(sock, &len, sizeof(len));
        vector<char> errBuf(len + 1);
        recvAll(sock, errBuf.data(), len);
        errBuf[len] = '\0';
        cout << "[client] Server error: " << errBuf.data() << "\n";
        return;
    }

    if (resp != TRANSFER_SUCCESS)
    {
        cout << "[client] Unexpected response from server.\n";
        return;
    }

    uint32_t fileSize;
    recvAll(sock, &fileSize, sizeof(fileSize));

    string outPath = string(DOWNLOAD_DIR) + "/" + fileName;
    ofstream out(outPath, ios::binary);
    if (!out)
    {
        cout << "[client] Cannot create output file: " << outPath << "\n";
        return;
    }

    uint32_t totalChunks = (fileSize + CHUNK_SIZE - 1) / CHUNK_SIZE;
    cout << "[client] Downloading " << fileName
         << "  (" << fileSize << " bytes, " << totalChunks << " chunks)...\n";

    for (uint32_t i = 0; i < totalChunks; ++i)
    {
        ChunkHeader hdr;
        recvAll(sock, &hdr, sizeof(hdr));

        vector<char> data(hdr.chunkSize);
        recvAll(sock, data.data(), hdr.chunkSize);
        out.write(data.data(), hdr.chunkSize);

        cout << "  chunk " << hdr.chunkIndex + 1
             << "/" << hdr.totalChunks << " received\n";
    }

    out.close();
    cout << "[client] Download complete!  Saved to: " << outPath << "\n";
}

// ── main ─────────────────────────────────────────────────────────────────────

int main(int argc, char* argv[])
{
    // Auto-create downloads directory
    fs::create_directories(DOWNLOAD_DIR);

    const char* serverIp = (argc >= 2) ? argv[1] : DEFAULT_IP;

    cout << "╔══════════════════════════════════╗\n";
    cout << "║   ShareNet Client  —  Phase 2   ║\n";
    cout << "╚══════════════════════════════════╝\n";
    cout << "Server: " << serverIp << ":" << PORT << "\n\n";
    cout << "1. List files\n";
    cout << "2. Upload a file\n";
    cout << "3. Download a file\n";
    cout << "Choice: ";

    int choice;
    if (!(cin >> choice))
    {
        cout << "[client] Invalid input.\n";
        return 1;
    }

    // Connect to server
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) { cerr << "[client] socket() failed\n"; return 1; }

    sockaddr_in serverAddr{};
    serverAddr.sin_family = AF_INET;
    serverAddr.sin_port   = htons(PORT);
    inet_pton(AF_INET, serverIp, &serverAddr.sin_addr);

    if (connect(sock, reinterpret_cast<sockaddr*>(&serverAddr),
                sizeof(serverAddr)) < 0)
    {
        cerr << "[client] Connection failed. Is the server running?\n";
        close(sock);
        return 1;
    }

    cout << "[client] Connected to server.\n\n";

    switch (choice)
    {
        case 1: requestList(sock);  break;
        case 2: uploadFile(sock);   break;
        case 3: downloadFile(sock); break;
        default: cout << "[client] Invalid choice.\n";
    }

    close(sock);
    return 0;
}