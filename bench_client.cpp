#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <cstring>
#include <chrono>
#include <iostream>

int main()
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(8080);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

    if(connect(fd, (struct sockaddr*)&addr, sizeof(addr)) < 0)
    {
        perror("connect");
        return 1;
    }

    const int N = 100000;
    const char* req = "SET a 1\n";
    char buf[256];

    for(int i = 0; i < 1000; i++)
    {
        ssize_t w = write(fd, req, strlen(req));
        ssize_t r = read(fd, buf, sizeof(buf));
        if(w <= 0 || r <= 0) { perror("io"); break; }
    }

    auto t0 = std::chrono::steady_clock::now();
    for(int i = 0; i < N; i++)
    {
        ssize_t w = write(fd, req, strlen(req));
        ssize_t r = read(fd, buf, sizeof(buf));
        if( w <= 0 || r <= 0) { perror("io"); break; }
    }

    auto t1 = std::chrono::steady_clock::now();
    double sec = std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count() / 1e9;
    double rps = N / sec;

    std::cout << "requests: " << N << ", time: " << sec << " s, " << "throughput: " << (long)rps << " req/sec\n";

    return 0;
}
