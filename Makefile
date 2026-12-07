# Linux/macOS or MSYS2/MinGW:  make    (produces solus or solus.exe)
# Every .cpp in this folder is built (tests/ is a subfolder, so its programs are not included).
CXX ?= g++
CXXFLAGS = -std=c++17 -Wall -Wextra -O2
SRC = $(wildcard *.cpp)
HDR = $(wildcard *.h)

solus: $(SRC) $(HDR)
	$(CXX) $(CXXFLAGS) -o $@ $(SRC)

clean:
	rm -f solus solus.exe
