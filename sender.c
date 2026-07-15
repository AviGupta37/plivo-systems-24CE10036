#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <unistd.h>
#include <stdint.h>

#define FRAME_BYTES 160
#define PKT_BYTES 164

// Store a history of payloads for FEC and NACK retransmissions
unsigned char history[65536][FRAME_BYTES];

int main(void) {
    int in_fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in in_addr = {0};
    in_addr.sin_family = AF_INET;
    in_addr.sin_port = htons(47010);
    in_addr.sin_addr.s_addr = inet_addr("127.0.0.1");
    bind(in_fd, (struct sockaddr *)&in_addr, sizeof(in_addr));

    int nack_fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in nack_addr = {0};
    nack_addr.sin_family = AF_INET;
    nack_addr.sin_port = htons(47004);
    nack_addr.sin_addr.s_addr = inet_addr("127.0.0.1");
    bind(nack_fd, (struct sockaddr *)&nack_addr, sizeof(nack_addr));

    int out_fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in relay = {0};
    relay.sin_family = AF_INET;
    relay.sin_port = htons(47001);
    relay.sin_addr.s_addr = inet_addr("127.0.0.1");

    int max_fd = (in_fd > nack_fd) ? in_fd : nack_fd;
    uint32_t max_send_seq = 0;

    while (1) {
        fd_set read_fds;
        FD_ZERO(&read_fds);
        FD_SET(in_fd, &read_fds);
        FD_SET(nack_fd, &read_fds);

        struct timeval tv = {0, 5000}; // 5ms timeout
        select(max_fd + 1, &read_fds, NULL, NULL, &tv);

        // 1. Handle incoming frames from the Source
        if (FD_ISSET(in_fd, &read_fds)) {
            unsigned char buf[2048];
            ssize_t n = recvfrom(in_fd, buf, sizeof(buf), 0, NULL, NULL);
            if (n == PKT_BYTES) {
                uint32_t net_seq;
                memcpy(&net_seq, buf, 4);
                uint32_t seq = ntohl(net_seq);
                
                // Store in history
                memcpy(history[seq % 65536], buf + 4, FRAME_BYTES);
                if (seq > max_send_seq) max_send_seq = seq;

                // Send primary packet
                sendto(out_fd, buf, n, 0, (struct sockaddr *)&relay, sizeof(relay));

                // Send FEC packet every 2nd frame (when seq is odd)
                if (seq % 2 == 1 && seq > 0) {
                    unsigned char fec_buf[PKT_BYTES];
                    // Set MSB to 1 to flag as an FEC packet to the receiver
                    uint32_t fec_seq = htonl(seq | 0x80000000); 
                    memcpy(fec_buf, &fec_seq, 4);
                    
                    // XOR payload N-1 and N
                    for (int i = 0; i < FRAME_BYTES; i++) {
                        fec_buf[4 + i] = history[(seq - 1) % 65536][i] ^ history[seq % 65536][i];
                    }
                    sendto(out_fd, fec_buf, PKT_BYTES, 0, (struct sockaddr *)&relay, sizeof(relay));
                }
            }
        }

        // 2. Handle NACK requests from the Receiver
        if (FD_ISSET(nack_fd, &read_fds)) {
            unsigned char nack_buf[4];
            ssize_t n = recvfrom(nack_fd, nack_buf, 4, 0, NULL, NULL);
            if (n == 4) {
                uint32_t nack_seq;
                memcpy(&nack_seq, nack_buf, 4);
                nack_seq = ntohl(nack_seq);
                
                if (nack_seq <= max_send_seq) {
                    unsigned char resend_buf[PKT_BYTES];
                    uint32_t net_seq = htonl(nack_seq);
                    memcpy(resend_buf, &net_seq, 4);
                    memcpy(resend_buf + 4, history[nack_seq % 65536], FRAME_BYTES);
                    sendto(out_fd, resend_buf, PKT_BYTES, 0, (struct sockaddr *)&relay, sizeof(relay));
                }
            }
        }
    }
    return 0;
}