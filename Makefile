# Linux/macOS or MSYS2/MinGW:  make    (produces solus or solus.exe)
CXX ?= g++
CXXFLAGS = -std=c++17 -Wall -Wextra -O2
SRC = main.cpp kernel.cpp shell.cpp platform.cpp

solus: $(SRC) config.h kernel.h shell.h platform.h message.h
	$(CXX) $(CXXFLAGS) -o $@ $(SRC)

clean:
	rm -f solus solus.exe
