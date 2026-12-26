# ============================================================================
# Makefile for SLA Scheduler (Banking & Fintech Priority Dispatch)
# ============================================================================

CXX = g++
CXXFLAGS = -std=c++17 -Wall -Wextra -O2

TARGET = sla_scheduler
HEADERS = PaymentRequest.hpp PaymentQueue.hpp TimingWheel.hpp MemoryArena.hpp SlaScheduler.hpp

all: $(TARGET)

$(TARGET): main.cpp $(HEADERS)
	$(CXX) $(CXXFLAGS) main.cpp -o $(TARGET)

run: $(TARGET)
	./$(TARGET)

clean:
	rm -f $(TARGET)

.PHONY: all run clean
