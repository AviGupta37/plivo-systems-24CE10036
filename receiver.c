#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <unistd.h>
#include <stdint.h>
#include <stdbool.h>
#include <time.h>

#define FRAME_BYTES 160
#define PKT_BYTES 164

bool received[65536] = {false};
unsigned char payloads[65536][FRAME_BYTES];
uint64_t missing_since[65536] = {0};
uint64_t last_nack_time[65536] = {0};

uint64_t current_time_ms() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int main(void) {
    int in_fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in in_addr = {0};
    in_addr.sin_family = AF_INET;
    in_addr.sin_port = htons(47002);
    in_addr.sin_addr.s_addr = inet_addr("127.0.0.1");
    bind(in_fd, (struct sockaddr *)&in_addr, sizeof(in_addr));

    int out_fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in player = {0};
    player.sin_family = AF_INET;
    player.sin_port = htons(47020);
    player.sin_addr.s_addr = inet_addr("127.0.0.1");

    int nack_fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in relay_fb = {0};
    relay_fb.sin_family = AF_INET;
    relay_fb.sin_port = htons(47003);
    relay_fb.sin_addr.s_addr = inet_addr("127.0.0.1");

    uint32_t max_seq = 0;

    while (1) {
        fd_set read_fds;
        FD_ZERO(&read_fds);
        FD_SET(in_fd, &read_fds);

        struct timeval tv = {0, 2000}; // 2ms timeout
        select(in_fd + 1, &read_fds, NULL, NULL, &tv);
        uint64_t now = current_time_ms();

        // 1. Process incoming stream and FEC
        if (FD_ISSET(in_fd, &read_fds)) {
            unsigned char buf[2048];
            ssize_t n = recvfrom(in_fd, buf, sizeof(buf), 0, NULL, NULL);
            if (n == PKT_BYTES) {
                uint32_t net_seq;
                memcpy(&net_seq, buf, 4);
                uint32_t seq = ntohl(net_seq);
                
                bool is_fec = (seq & 0x80000000) != 0;
                seq &= 0x7FFFFFFF;

                if (seq > max_seq) max_seq = seq;

                if (!is_fec) {
                    if (!received[seq]) {
                        received[seq] = true;
                        memcpy(payloads[seq], buf + 4, FRAME_BYTES);
                        sendto(out_fd, buf, PKT_BYTES, 0, (struct sockaddr *)&player, sizeof(player));
                    }
                } else {
                    // FEC packet processing (covers seq-1 and seq)
                    uint32_t s1 = seq - 1;
                    uint32_t s2 = seq;
                    
                    if (received[s1] && !received[s2]) {
                        received[s2] = true;
                        for (int i = 0; i < FRAME_BYTES; i++) payloads[s2][i] = payloads[s1][i] ^ buf[4 + i];
                        
                        unsigned char out_buf[PKT_BYTES];
                        uint32_t net_s2 = htonl(s2);
                        memcpy(out_buf, &net_s2, 4);
                        memcpy(out_buf + 4, payloads[s2], FRAME_BYTES);
                        sendto(out_fd, out_buf, PKT_BYTES, 0, (struct sockaddr *)&player, sizeof(player));
                    } 
                    else if (!received[s1] && received[s2]) {
                        received[s1] = true;
                        for (int i = 0; i < FRAME_BYTES; i++) payloads[s1][i] = payloads[s2][i] ^ buf[4 + i];
                        
                        unsigned char out_buf[PKT_BYTES];
                        uint32_t net_s1 = htonl(s1);
                        memcpy(out_buf, &net_s1, 4);
                        memcpy(out_buf + 4, payloads[s1], FRAME_BYTES);
                        sendto(out_fd, out_buf, PKT_BYTES, 0, (struct sockaddr *)&player, sizeof(player));
                    }
                }
            }
        }

        // 2. Jitter Buffer / NACK logic
        // Only check a recent window to avoid iterating over thousands of frames
        uint32_t start_seq = (max_seq > 100) ? (max_seq - 100) : 0;
        for (uint32_t i = start_seq; i < max_seq; i++) {
            if (!received[i]) {
                if (missing_since[i] == 0) {
                    missing_since[i] = now;
                } else if (now - missing_since[i] > 15 && now - last_nack_time[i] > 30) {
                    // Packet missing for >15ms. NACK it. Wait 30ms before NACKing again.
                    uint32_t net_nack = htonl(i);
                    sendto(nack_fd, &net_nack, 4, 0, (struct sockaddr *)&relay_fb, sizeof(relay_fb));
                    last_nack_time[i] = now;
                }
            }
        }
    }
    return 0;
}