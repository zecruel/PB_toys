
# Compilador e flags base
CC       := gcc
CFLAGS   := -O2 -DNO_SSL
DEPFLAGS := -MMD -MP

LIB_TIMING_DIR	:= third/timinglib
LIB_CIVET_DIR	:= third/civetweb
LIB_61850_DIR	:= third/libiec61850

# Diretórios de saída
BUILD_DIR := build
BIN_DIR   := bin

# Caminhos dos headers das bibliotecas
INC_DIRS  := -I$(LIB_TIMING_DIR) -I$(LIB_CIVET_DIR) -I$(LIB_61850_DIR)/.install/include
CFLAGS    += $(INC_DIRS)

# ==============================================================================
# 1. BIBLIOTECAS DE TERCEIROS (COM MAKEFILE PRÓPRIO)
# ==============================================================================
# # Busca os arquivos .c de cada biblioteca e define seus respectivos objetos .o
LIB_TIMING_SRCS  := $(wildcard $(LIB_TIMING_DIR)/*.c)
LIB_TIMING_OBJS  := $(patsubst %.c, $(BUILD_DIR)/%.o, $(LIB_TIMING_SRCS))
LIB_CIVET_SRCS  := $(wildcard $(LIB_CIVET_DIR)/*.c)
LIB_CIVET_OBJS  := $(patsubst %.c, $(BUILD_DIR)/%.o, $(LIB_CIVET_SRCS))
# Caminhos para os arquivos estáticos (.a) gerados pelos Makefiles das libs
LIB_61850 := $(LIB_61850_DIR)/.install/lib/libiec61850.a

# Mapeia todos os fontes das libs para que o Make saiba quando chamar o sub-make
LIB_61850_SRCS := $(shell find $(LIB_61850_DIR) -name '*.c' -o -name '*.h' -o -name 'Makefile')

# ==============================================================================
# 2. CONFIGURAÇÃO DE PERMISSÕES (LINUX CAPABILITIES)
# ==============================================================================
# cap_net_raw,cap_net_admin : Acesso Ethernet em baixo nível (raw sockets, promiscuous mode)
# cap_sys_nice              : Mudança de prioridade do scheduler para Real-Time (SCHED_FIFO/RR)
# cap_ipc_lock              : Uso de Shared Memory com mlock/mlockall (evita swap em RT)
CAPS_RT := "cap_net_raw,cap_net_admin,cap_sys_nice,cap_ipc_lock=eip"

# ==============================================================================
# 3. APLICATIVOS E DEPENDÊNCIAS PRÓPRIAS
# ==============================================================================
# --- App 1: Aplicação Real-Time com acesso Ethernet e SHM ---
APP1_NAME    := $(BIN_DIR)/goose_inject
APP1_SRCS    := $(wildcard apps/goose_inject/*.c)
APP1_OBJS    := $(patsubst %.c, $(BUILD_DIR)/%.o, $(APP1_SRCS))
APP1_LIBS    := $(LIB_CIVET_OBJS) $(LIB_61850)
APP1_LDFLAGS := -lpthread -llua -lm -lc

# --- App 2: Aplicação secundária (usa apenas SHM) ---
APP2_NAME    := $(BIN_DIR)/sv_inject
APP2_SRCS    := $(wildcard apps/sv_inject/*.c)
APP2_OBJS    := $(patsubst %.c, $(BUILD_DIR)/%.o, $(APP2_SRCS))
APP2_LIBS    := $(LIB_TIMING_OBJS) $(LIB_61850)
APP2_LDFLAGS := -lpthread -llua -lm -lc

# --- App 3: Aplicação Real-Time com acesso Ethernet e SHM ---
APP3_NAME    := $(BIN_DIR)/sv_oscilo
APP3_SRCS    := $(wildcard apps/sv_oscilo/*.c)
APP3_OBJS    := $(patsubst %.c, $(BUILD_DIR)/%.o, $(APP3_SRCS))
APP3_LIBS    := $(LIB_CIVET_OBJS) $(LIB_61850)
APP3_LDFLAGS := -lpthread -llua -lm -lc

# --- App 4: Aplicação Real-Time com acesso Ethernet e SHM ---
APP4_NAME    := $(BIN_DIR)/sv_subscrib
APP4_SRCS    := $(wildcard apps/sv_subscrib/*.c)
APP4_OBJS    := $(patsubst %.c, $(BUILD_DIR)/%.o, $(APP4_SRCS))
APP4_LIBS    := $(LIB_61850)
APP4_LDFLAGS := -lpthread -llua -lm -lc

# --- App 5: Aplicação Real-Time com acesso Ethernet e SHM ---
APP5_NAME    := $(BIN_DIR)/fault_recorder
APP5_SRCS    := $(wildcard apps/fault_recorder/*.c)
APP5_OBJS    := $(patsubst %.c, $(BUILD_DIR)/%.o, $(APP5_SRCS))
APP5_LIBS    := $(LIB_TIMING_OBJS) $(LIB_61850)
APP5_LDFLAGS := -lpthread -llua -lm -lc

# --- App 6: Aplicação Real-Time com acesso Ethernet e SHM ---
APP6_NAME    := $(BIN_DIR)/goose_subscrib
APP6_SRCS    := $(wildcard apps/goose_subscrib/*.c)
APP6_OBJS    := $(patsubst %.c, $(BUILD_DIR)/%.o, $(APP6_SRCS))
APP6_LIBS    := $(LIB_61850)
APP6_LDFLAGS := -lpthread -llua -lm -lc

TARGETS := $(APP1_NAME) $(APP2_NAME) $(APP3_NAME) $(APP4_NAME) $(APP5_NAME) $(APP6_NAME)


# ==============================================================================
# 4. REGRAS PRINCIPAIS DE COMPILAÇÃO
# ==============================================================================
.PHONY: all clean clean-libs

all: $(TARGETS)

# Regras que invocam o Makefile interno de cada biblioteca se algum fonte mudar
$(LIB_61850): $(LIB_61850_SRCS)
	$(MAKE) -C $(LIB_61850_DIR) install
	@touch -c $@

# Compilação e aplicação de capabilities no App 1
$(APP1_NAME): $(APP1_LIBS) $(APP1_OBJS)
	@mkdir -p $(@D)
	$(CC) $(APP1_OBJS) $(APP1_LIBS) -o $@ $(APP1_LDFLAGS)
	chmod 755 $@
	sudo setcap $(CAPS_RT) $@

# Compilação do App 2 (exemplo sem acesso Ethernet, apenas SHM)
$(APP2_NAME): $(APP2_LIBS) $(APP2_OBJS)
	@mkdir -p $(@D)
	$(CC) $(APP2_OBJS) $(APP2_LIBS) -o $@ $(APP2_LDFLAGS)
	chmod 755 $@
	sudo setcap $(CAPS_RT) $@

# Compilação e aplicação de capabilities no App 3
$(APP3_NAME): $(APP3_LIBS) $(APP3_OBJS)
	@mkdir -p $(@D)
	$(CC) $(APP3_OBJS) $(APP3_LIBS) -o $@ $(APP3_LDFLAGS)
	chmod 755 $@
	sudo setcap $(CAPS_RT) $@

# Compilação e aplicação de capabilities no App 4
$(APP4_NAME): $(APP4_LIBS) $(APP4_OBJS)
	@mkdir -p $(@D)
	$(CC) $(APP4_OBJS) $(APP4_LIBS) -o $@ $(APP4_LDFLAGS)
	chmod 755 $@
	sudo setcap $(CAPS_RT) $@

# Compilação e aplicação de capabilities no App 5
$(APP5_NAME): $(APP5_LIBS) $(APP5_OBJS)
	@mkdir -p $(@D)
	$(CC) $(APP5_OBJS) $(APP5_LIBS) -o $@ $(APP5_LDFLAGS)
	chmod 755 $@
	sudo setcap $(CAPS_RT) $@

# Compilação e aplicação de capabilities no App 6
$(APP6_NAME): $(APP6_LIBS) $(APP6_OBJS)
	@mkdir -p $(@D)
	$(CC) $(APP6_OBJS) $(APP6_LIBS) -o $@ $(APP6_LDFLAGS)
	chmod 755 $@
	sudo setcap $(CAPS_RT) $@

# Compilação dos objetos .o dos seus aplicativos
$(BUILD_DIR)/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(DEPFLAGS) -c $< -o $@

# Rastreamento automático de headers (.h) dos seus aplicativos
-include $(shell find $(BUILD_DIR) -name '*.d' 2>/dev/null)

# Limpa apenas seus aplicativos
clean:
	rm -rf $(BUILD_DIR) $(BIN_DIR)

# Limpa também as bibliotecas de terceiros
clean-libs: clean
	$(MAKE) -C $(LIB_61850_DIR) clean
	rm -rf $(LIB_61850_DIR)/.install
