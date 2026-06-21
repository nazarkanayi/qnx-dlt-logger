CXX = q++
CXXFLAGS = -Vgcc_ntox86_64 -std=c++17 -Wall -Wextra -O2

# Added library flag for QNX network socket support
LIBS = -lsocket

TARGET = qnx_dlt_log_gateway
OBJS = dlt_gateway.o dlt_packet.o dlt_socket_sender.o

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $(OBJS) $(LIBS)

dlt_gateway.o: dlt_gateway.cpp log_shared_memory.h dlt_packet.h dlt_socket_sender.h
	$(CXX) $(CXXFLAGS) -c -o $@ dlt_gateway.cpp

dlt_packet.o: dlt_packet.cpp dlt_packet.h log_shared_memory.h
	$(CXX) $(CXXFLAGS) -c -o $@ dlt_packet.cpp

dlt_socket_sender.o: dlt_socket_sender.cpp dlt_socket_sender.h
	$(CXX) $(CXXFLAGS) -c -o $@ dlt_socket_sender.cpp

clean:
	rm -f $(TARGET) *.o
