#include <stdio.h>

#include <stdlib.h>

#include <string.h>

#include <unistd.h>

#include <pthread.h>

#include <arpa/inet.h>

#include <sys/socket.h>

#include <sys/select.h>

#include <netdb.h>

#define BufferSize 4096

typedef struct {
    int Fd;
    int StopPipeRead;
}
SocketArgs;

void PrintHelp(const char * ProgramName) {
    fprintf(stderr, "\nUsage: %s [options]\n\n", ProgramName);
    fprintf(stderr, "  -s <host>   Target host (connect mode)\n");
    fprintf(stderr, "  -p <port>   Port number\n");
    fprintf(stderr, "  -l          Listen mode\n");
    fprintf(stderr, "  -c          Connect mode\n");
    fprintf(stderr, "  -h          Print this help\n\n");
    fprintf(stderr, "Examples:\n");
    fprintf(stderr, "  %s -l -p 4444\n", ProgramName);
    fprintf(stderr, "  %s -c -s 192.168.1.10 -p 4444\n\n", ProgramName);
    exit(0);
}

void * StdinToSocket(void * Arg) {
    SocketArgs * Args = (SocketArgs * ) Arg;
    char Buf[BufferSize];
    ssize_t BytesRead;
    fd_set ReadFds;
    int MaxFd = (STDIN_FILENO > Args -> StopPipeRead ? STDIN_FILENO : Args -> StopPipeRead) + 1;

    while (1) {
        FD_ZERO( & ReadFds);
        FD_SET(STDIN_FILENO, & ReadFds);
        FD_SET(Args -> StopPipeRead, & ReadFds);

        if (select(MaxFd, & ReadFds, NULL, NULL, NULL) < 0)
            break;

        if (FD_ISSET(Args -> StopPipeRead, & ReadFds))
            break;

        if (FD_ISSET(STDIN_FILENO, & ReadFds)) {
            BytesRead = read(STDIN_FILENO, Buf, sizeof(Buf));
            if (BytesRead <= 0)
                break;
            if (send(Args -> Fd, Buf, BytesRead, 0) <= 0)
                break;
        }
    }

    shutdown(Args -> Fd, SHUT_WR);
    return NULL;
}

void HandleStream(int Fd) {
    int StopPipe[2];
    pipe(StopPipe);

    pthread_t Thread;
    SocketArgs Args = {
        Fd,
        StopPipe[0]
    };
    pthread_create( & Thread, NULL, StdinToSocket, & Args);

    char Buf[BufferSize];
    ssize_t BytesRead;
    while ((BytesRead = recv(Fd, Buf, sizeof(Buf), 0)) > 0)
        write(STDOUT_FILENO, Buf, BytesRead);

    write(StopPipe[1], "x", 1);
    pthread_join(Thread, NULL);
    close(StopPipe[0]);
    close(StopPipe[1]);
    close(Fd);
}

void StartListenMode(const char * Port) {
    int ServerFd;
    struct sockaddr_in Addr;
    int Opt = 1;

    ServerFd = socket(AF_INET, SOCK_STREAM, 0);
    if (ServerFd < 0) {
        perror("socket");
        exit(1);
    }

    setsockopt(ServerFd, SOL_SOCKET, SO_REUSEADDR, & Opt, sizeof(Opt));

    memset( & Addr, 0, sizeof(Addr));
    Addr.sin_family = AF_INET;
    Addr.sin_addr.s_addr = INADDR_ANY;
    Addr.sin_port = htons((uint16_t) atoi(Port));

    if (bind(ServerFd, (struct sockaddr * ) & Addr, sizeof(Addr)) < 0) {
        perror("bind");
        exit(1);
    }
    if (listen(ServerFd, 1) < 0) {
        perror("listen");
        exit(1);
    }

    fprintf(stderr, "[*] Listening on 0.0.0.0:%s\n", Port);

    struct sockaddr_in ClientAddr;
    socklen_t ClientLen = sizeof(ClientAddr);
    int ClientFd = accept(ServerFd, (struct sockaddr * ) & ClientAddr, & ClientLen);
    if (ClientFd < 0) {
        perror("accept");
        exit(1);
    }

    fprintf(stderr, "[+] Connection from %s:%d\n",
        inet_ntoa(ClientAddr.sin_addr),
        ntohs(ClientAddr.sin_port));

    close(ServerFd);
    HandleStream(ClientFd);
    fprintf(stderr, "[-] Connection closed\n");
}

void StartConnectMode(const char * Host,
    const char * Port) {
    struct addrinfo Hints, * Res;
    memset( & Hints, 0, sizeof(Hints));
    Hints.ai_family = AF_UNSPEC;
    Hints.ai_socktype = SOCK_STREAM;

    if (getaddrinfo(Host, Port, & Hints, & Res) != 0) {
        fprintf(stderr, "[!] FailedToResolveHost: %s\n", Host);
        exit(1);
    }

    int Fd = socket(Res -> ai_family, Res -> ai_socktype, Res -> ai_protocol);
    if (Fd < 0) {
        perror("socket");
        exit(1);
    }

    if (connect(Fd, Res -> ai_addr, Res -> ai_addrlen) < 0) {
        perror("connect");
        exit(1);
    }

    freeaddrinfo(Res);
    fprintf(stderr, "[+] Connected to %s:%s\n", Host, Port);
    HandleStream(Fd);
    fprintf(stderr, "[-] Connection closed\n");
}

typedef struct {
    char Host[256];
    char Port[16];
    int ModeListenSet;
    int ModeConnectSet;
}
CliArgs;

CliArgs ParseArgs(int Argc, char * Argv[]) {
    CliArgs Result;
    memset( & Result, 0, sizeof(Result));

    for (int I = 1; I < Argc; I++) {
        if (strcmp(Argv[I], "-h") == 0) {
            PrintHelp(Argv[0]);
        } else if (strcmp(Argv[I], "-l") == 0) {
            Result.ModeListenSet = 1;
        } else if (strcmp(Argv[I], "-c") == 0) {
            Result.ModeConnectSet = 1;
        } else if (strcmp(Argv[I], "-s") == 0 && I + 1 < Argc) {
            strncpy(Result.Host, Argv[++I], sizeof(Result.Host) - 1);
        } else if (strcmp(Argv[I], "-p") == 0 && I + 1 < Argc) {
            strncpy(Result.Port, Argv[++I], sizeof(Result.Port) - 1);
        } else {
            fprintf(stderr, "[!] Unknown option: %s\n", Argv[I]);
            PrintHelp(Argv[0]);
        }
    }

    return Result;
}

int main(int Argc, char * Argv[]) {
    if (Argc < 2) PrintHelp(Argv[0]);

    CliArgs Args = ParseArgs(Argc, Argv);

    if (strlen(Args.Port) == 0) {
        fprintf(stderr, "[!] Port is required (-p <port>)\n");
        exit(1);
    }

    if (Args.ModeListenSet) {
        StartListenMode(Args.Port);
    } else if (Args.ModeConnectSet) {
        if (strlen(Args.Host) == 0) {
            fprintf(stderr, "[!] Host is required for connect mode (-s <host>)\n");
            exit(1);
        }
        StartConnectMode(Args.Host, Args.Port);
    } else {
        fprintf(stderr, "[!] Specify mode: -l (listen) or -c (connect)\n");
        PrintHelp(Argv[0]);
    }

    return 0;
}