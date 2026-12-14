# Build from the plugin directory with ./build-native.
OUT ?= build/host
CXXFLAGS := -std=c++17 -O2 -Wall -Wextra -Werror -fstack-protector-strong -fPIE -pthread -MMD -MP
LIBS := gio-2.0 json-c libpulse
CPPFLAGS = -Inative $(patsubst -I%,-isystem %,$(shell pkg-config --cflags $(LIBS)))
LDLIBS = $(shell pkg-config --libs $(LIBS))
LDFLAGS := -pie -pthread -Wl,--as-needed,-z,relro,-z,now
ifneq ($(PKG_CONFIG_SYSROOT_DIR),)
LDFLAGS += -L$(PKG_CONFIG_SYSROOT_DIR)/usr/lib -Wl,-rpath-link,$(PKG_CONFIG_SYSROOT_DIR)/usr/lib -Wl,--allow-shlib-undefined
endif
CORE := $(addprefix $(OUT)/,actions.o audio.o focus.o io.o media.o receiver.o)
.PHONY: receiver check-programs clients
receiver: $(OUT)/receive
clients: $(OUT)/tv-link
check-programs: $(OUT)/native-session $(OUT)/native-audio $(OUT)/native-media $(OUT)/test-link

$(OUT):
	mkdir -p "$@"
$(OUT)/%.o: native/%.cpp native/Makefile | $(OUT)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(OUT)/native-%.o: tests/native-%.cpp native/Makefile | $(OUT)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(OUT)/receive: $(CORE) $(OUT)/main.o
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@
$(OUT)/native-session: $(CORE) $(OUT)/native-session.o
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@
$(OUT)/native-media: $(OUT)/native-media.o $(OUT)/media.o
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@
$(OUT)/native-audio: $(OUT)/native-audio.o $(OUT)/audio.o
	$(CXX) $(LDFLAGS) $^ $(LDLIBS) -o $@
BRIDGE := native/client.cpp native/client_protocol.h native/account.h native/Makefile
$(OUT)/tv-link: $(BRIDGE) | $(OUT)
	$(CXX) $(CXXFLAGS) $< $(LDFLAGS) -o $@
$(OUT)/test-link: $(BRIDGE) | $(OUT)
	$(CXX) $(CXXFLAGS) -DTVREMOTE_TEST_TRANSPORT $< $(LDFLAGS) -o $@

-include $(wildcard $(OUT)/*.d)
