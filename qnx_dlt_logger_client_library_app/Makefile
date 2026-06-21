CXX = q++
AR = ar
CXXFLAGS = -Vgcc_ntox86_64 -std=c++17 -Wall -Wextra -O2
ARFLAGS = rcs

LIB = libqnx_dlt_logger_client.a
LIB_OBJS = logger_client.o logger_client_impl.o
TARGETS = dlt_logger_app dlt_logger_client_sample

.PHONY: all clean

all: $(LIB) $(TARGETS)

$(LIB): $(LIB_OBJS)
	$(AR) $(ARFLAGS) $@ $^

logger_client.o: logger_client.cpp logger_client.h logger_client_impl.h
	$(CXX) $(CXXFLAGS) -c -o $@ logger_client.cpp

logger_client_impl.o: logger_client_impl.cpp logger_client_impl.h logger_client_internal.h log_shared_memory.h
	$(CXX) $(CXXFLAGS) -c -o $@ logger_client_impl.cpp

dlt_logger_app: logger_app.cpp log_shared_memory.h
	$(CXX) $(CXXFLAGS) -o $@ logger_app.cpp

dlt_logger_client_sample: logger_client_sample.cpp logger_client.h $(LIB)
	$(CXX) $(CXXFLAGS) -o $@ logger_client_sample.cpp $(LIB)

clean:
	rm -f $(TARGETS) $(LIB) *.o
