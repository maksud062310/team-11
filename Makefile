CC = gcc
CFLAGS = -Wall -O2 -pthread

all: server worker client

server: src/server.c src/jobs.c src/jobs.h src/journal.h src/common.h
	$(CC) $(CFLAGS) -o server src/server.c src/jobs.c

worker: src/worker.c src/common.h
	$(CC) $(CFLAGS) -o worker src/worker.c

client: src/client.c src/common.h
	$(CC) $(CFLAGS) -o client src/client.c

clean:
	rm -f server worker client

.PHONY: all clean
