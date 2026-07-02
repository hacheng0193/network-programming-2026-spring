# 編譯器
CXX = g++
CXXFLAGS = -std=c++17 -Wall -O2

# 來源檔案
SRCS = $(wildcard *.cpp)

# 產生 bin/xxx
BINS = $(SRCS:%.cpp=bin/%)

# 要複製的系統指令
SYS_CMDS = ls cat wc
SYS_BINS = $(SYS_CMDS:%=bin/%)

# 預設目標
all: $(BINS) $(SYS_BINS)

# 建立 bin 資料夾
bin:
	mkdir -p bin

# 編譯 cpp → bin/xxx
bin/%: %.cpp | bin
	$(CXX) $(CXXFLAGS) $< -o $@

# 複製系統指令
bin/%: | bin
	cp /bin/$* bin/ 2>/dev/null || cp /usr/bin/$* bin/

# 清除
clean:
	rm -rf bin

.PHONY: all clean