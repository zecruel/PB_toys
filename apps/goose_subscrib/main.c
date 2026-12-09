/*
 * goose_subscrib.c
 *
 * Program for GOOSE subscriber
 * This program capture GOOSE streams and write their data to a shared memory space.
 * The configuration file, in Lua laguage, must inform the AppId and desired dataset
 * objects indexes to store data. We assume a dataset always formed by a Boolean, with 
 * its status data, and its quality word (4 bytes).
 *
 * Used libs:
 *   - libiec61850
 *   - Lua
 *
 * Compile:
 * gcc -O3 -std=c17 goose_subscrib.c -pthread -Iinclude -Llib -liec61850 -llua -lm -o sv_subscrib
 *
 * To execute without sudo permission, change program's capabilities by:
 * sudo setcap "cap_sys_nice=ep cap_ipc_lock=ep cap_net_raw+eip" ./sv_subscrib
 *
 * if not work, try:
 * sudo sysctl -w kernel.sched_rt_runtime_us=-1
 * 
 */

#include <stdint.h>  // For `uint8_t`, `int8_t`, etc.
#include "hal_thread.h"
#include <signal.h>
#include <stdio.h>
#include <pthread.h>
#include "goose_receiver.h"
#include "goose_subscriber.h"
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
/* shared memory */
#include <sys/mman.h>

#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"

#define MAX_GOOSE_DS 32
#define GOOSE_BUF_SIZE 1000

struct goose_value {
  uint32_t st_num;
  struct timespec t;
  uint8_t ds[MAX_GOOSE_DS];
};

struct goose_stream{
  pthread_mutex_t mutex;
  pthread_cond_t cond;
  uint32_t flags;
  int AppId;
  int ds_size;
  int32_t pos;
  struct goose_value data[GOOSE_BUF_SIZE];
};

static bool running = true;
static int init = 0;

void sigint_handler(int signalId)
{
  running = 0;
}


void
gooseListener(GooseSubscriber subscriber, void* parameter)
{

  struct goose_stream *stream = parameter; 
  uint32_t st_num = GooseSubscriber_getStNum(subscriber);
  uint32_t pos = stream->pos;
  if (st_num != stream->data[pos].st_num){
    pthread_mutex_lock(&stream->mutex);
    pos++;
    if(pos >= GOOSE_BUF_SIZE) pos = 0;
    stream->pos = pos;
    stream->data[pos].st_num = st_num;
    clock_gettime(CLOCK_REALTIME, &(stream->data[pos].t)); 
    MmsValue* values = GooseSubscriber_getDataSetValues(subscriber);
    //uint32_t v_size = MmsValue_getArraySize (values);
    /*
    * Access to the data requires a priori knowledge of the data set.
    * We assume a data set consisting of Boolean values.
    * Follow each value, a word of 4 bytes with qualitiy information (ignored).
    * You can find the first INT32 value at byte position 0, the second value 
    * at byte position 8, the third value at byte position 16, and so on.
    *
    * To prevent damages due configuration, please check the length of the
    * data block of the SV message before accessing the data.
    */
    int i;
    uint32_t data = 0;
    printf("stnum=%d\n", st_num);
    for (i = 0; i < stream->ds_size; i++){
      MmsValue* v_mms = MmsValue_getElement(values, i*2);
      uint8_t value = 0;
      if (v_mms)
        value = MmsValue_getBoolean(v_mms);
      stream->data[pos].ds[i] = value;
      printf("%d,", stream->data[pos].ds[i]);
    }
    printf("%ld.%d\n", stream->data[pos].t.tv_sec, stream->data[pos].t.tv_nsec); 
    if (init) pthread_cond_broadcast(&stream->cond);
    else init = 1;
    pthread_mutex_unlock(&stream->mutex);

  }
}
int main (int argc, char** argv){

  char name[40] = "/goose_subs.teste";

  int fd = shm_open(name, O_CREAT | O_RDWR, 0666);
  ftruncate(fd, sizeof(struct goose_stream));
  struct goose_stream *test = mmap(NULL, sizeof(struct goose_stream),
    PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);

  // Inicializa mutex e condvar compartilhados
  pthread_mutexattr_t mattr;
  pthread_mutexattr_init(&mattr);
  pthread_mutexattr_setpshared(&mattr, PTHREAD_PROCESS_SHARED);
  pthread_mutex_init(&test->mutex, &mattr);
  /* init stream flags */
  test->flags = 0;
  
  pthread_condattr_t cattr;
  pthread_condattr_init(&cattr);
  pthread_condattr_setpshared(&cattr, PTHREAD_PROCESS_SHARED);
  pthread_cond_init(&test->cond, &cattr);

  test->pos = 0;
  test->AppId = 1000;
  test->ds_size = 4;

  GooseReceiver receiver = GooseReceiver_create();

  if (argc > 1) {
      printf("Set interface id: %s\n", argv[1]);
      GooseReceiver_setInterfaceId(receiver, argv[1]);
  }
  else {
      printf("Using interface eth0\n");
      GooseReceiver_setInterfaceId(receiver, "eth0");
  }

  GooseSubscriber subscriber = GooseSubscriber_create("Zecruel_Mestre/LLN0$GO$gcbGoose", NULL);

  uint8_t dstMac[6] = {0x01,0x0c,0xcd,0x01,0x00,0x01};
  GooseSubscriber_setDstMac(subscriber, dstMac);
  GooseSubscriber_setAppId(subscriber, 1000);

  GooseSubscriber_setListener(subscriber, gooseListener, (void *) test);

  GooseReceiver_addSubscriber(receiver, subscriber);

  GooseReceiver_start(receiver);

  if (GooseReceiver_isRunning(receiver)) {
      signal(SIGINT, sigint_handler);

      while (running) {
          Thread_sleep(100);
      }
  }
  else {
      printf("Failed to start GOOSE subscriber. Reason can be that the Ethernet interface doesn't exist or root permission are required.\n");
  }

  GooseReceiver_stop(receiver);

  GooseReceiver_destroy(receiver);
  return 0;
}
#if(0)

receptor:
#include <stdio.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#include "notif_var.h"

int main() {
    int fd = shm_open(SHM_NAME, O_RDWR, 0666);
    if (fd < 0) {
        perror("Erro ao abrir SHM");
        return 1;
    }

    // PASSO 1: Mapeia apenas o cabeçalho fixo para ler o tamanho configurado
    CanalNotificacao *header = mmap(NULL, sizeof(CanalNotificacao), PROT_READ, MAP_SHARED, fd, 0);
    size_t tam_msg = header->tamanho_dados;
    munmap(header, sizeof(CanalNotificacao)); // Desfaz o mapeamento parcial

    // PASSO 2: Mapeia a estrutura completa (cabeçalho + área dinâmica)
    size_t tam_total = sizeof(CanalNotificacao) + tam_msg;
    CanalNotificacao *canal = mmap(NULL, tam_total, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);

    pthread_mutex_lock(&canal->mutex);
    int ultimo_id = canal->evento_id;

    printf("[PID %d] Aguardando em buffer de %zu bytes...\n", getpid(), canal->tamanho_dados);

    while (canal->evento_id == ultimo_id) {
        pthread_cond_wait(&canal->cond, &canal->mutex);
    }

    printf("[PID %d] Recebido: %s\n", getpid(), canal->dados);
    pthread_mutex_unlock(&canal->mutex);

    munmap(canal, tam_total);
    close(fd);
    return 0;
}





int main(int argc, char** argv) {
  SVReceiver SV_receiver = SVReceiver_create();
  
  char *interface;
  char *config_file;
  int streams_len = 0;
  struct SV_stream streams[MAX_SV];
  SVSubscriber subs[MAX_SV];

  if (argc > 1) {
    SVReceiver_setInterfaceId(SV_receiver, argv[1]);
    printf("Set interface id: %s\n", argv[1]);
    interface = argv[1];
  }
  else {
    printf("Using interface eth0\n");
    SVReceiver_setInterfaceId(SV_receiver, "eth0");
    interface = "eth0";
  }

  if (argc > 2) {
    printf("Config file: %s\n", argv[2]);
    config_file = argv[2];
  }
  else {
    printf("Using default config file - sv_config.lua\n");
    config_file = "sv_config.lua";
  }
 
  /* Read config file with Lua interpreter */
  lua_State *L = luaL_newstate(); /* opens Lua */
  luaL_openlibs(L); /* opens the standard libraries */
  /* execute Lua config file */
  if (luaL_loadfile(L, config_file) || lua_pcall(L, 0, 0, 0)){
    printf("cannot run config. file: %s", lua_tostring(L, -1));
    return 1; /* error */
  }
  /* -------------------- parse config file  -------------------*/
	lua_getglobal(L, "sampled_values");
	if (lua_istable(L, -1)){
		
		/* iterate over table */
		lua_pushnil(L);  /* first key */
		while (lua_next(L, -2) != 0) { /* table index are shifted*/
			/* uses 'key' (at index -2) and 'value' (at index -1) */
			
			if (lua_istable(L, -1) && streams_len < MAX_SV - 1){
        int ok = 1;
        lua_getfield(L, -1, "AppId");
        if (lua_isinteger(L, -1)){
          streams[streams_len].AppId = lua_tointeger(L, -1);
          ok &= 1;
        } else ok = 0;
        lua_pop(L, 1);

        lua_getfield(L, -1, "samples_sec");
        if (lua_isinteger(L, -1)){
          streams[streams_len].smp_max = lua_tointeger(L, -1);
        } else streams[streams_len].smp_max = 4800;
        lua_pop(L, 1);
        
        lua_getfield(L, -1, "seconds");
        if (lua_isinteger(L, -1)){
          streams[streams_len].buf_max = lua_tointeger(L, -1) *
            streams[streams_len].smp_max;
        } else streams[streams_len].buf_max =
           2 * streams[streams_len].smp_max;
        lua_pop(L, 1);
        
        lua_getfield(L, -1, "dataset");
        if (lua_istable(L, -1)){
          int ds_size = 0, max = 0;
		      /* iterate over table */
          lua_pushnil(L);  /* first key */
		      while (lua_next(L, -2) != 0) { /* table index are shifted*/
			      /* uses 'key' (at index -2) and 'value' (at index -1) */
            if (lua_istable(L, -1)){
              lua_getfield(L, -1, "idx");
              if (lua_isinteger(L, -1)){
                int idx = lua_tointeger(L, -1);
                if (idx >= 0 && ds_size < MAX_DS-1) {
                  max = (idx > max)? idx : max;
                  streams[streams_len].ds_idx[ds_size] = idx * 8;
                  ds_size++;
                }
              }
              lua_pop(L, 1);
            }
            /* removes 'value'; keeps 'key' for next iteration */
			      lua_pop(L, 1);
		      }
          lua_pop(L, 1);
          if (ds_size == 0) ok = 0;
          else {
            qsort(streams[streams_len].ds_idx, ds_size, sizeof(int), comp_asc);
            streams[streams_len].ds_size = ds_size;
            streams[streams_len].payload_size = max * 8 + 8;
          }
        } else ok = 0;
        //lua_pop(L, 1);
        
        if (ok) {
          streams[streams_len].lock = 0;
          
          /* shared memory config */
          int oflags = O_RDWR | O_CREAT;  //O_RDONLY
	        int length = (1 + streams[streams_len].buf_max * streams[streams_len].ds_size) * sizeof(int32_t);
	        char name[40] = "/sv_subscriber.";
          strncat(name, lua_tostring(L, -2), 25);
	        int fd = shm_open(name, oflags, 0644 );
          if (fd < 1) return 1; /* error */
	        ftruncate(fd, length);
          int32_t *ptr = (int32_t *) mmap(NULL, length, PROT_READ|PROT_WRITE, MAP_SHARED, fd, 0);
          memset(ptr, 0, length); /* init all with 0 */
          streams[streams_len].pos = &ptr[0];
          streams[streams_len].data = &ptr[1];

          printf("stream name: %s, dataSet size: %d\n", name, streams[streams_len].ds_size);
          
          /* create subscriber, link callback and attach to receiver */
          subs[streams_len] = SVSubscriber_create(NULL, streams[streams_len].AppId);
          SVSubscriber_setListener(subs[streams_len], svUpdateListener, &streams[streams_len]);
          SVReceiver_addSubscriber(SV_receiver, subs[streams_len]);

          streams_len++;
			  }
      }
			/* removes 'value'; keeps 'key' for next iteration */
			lua_pop(L, 1);
		}
	}
  else {
    printf("Error in config. file: missing 'sampled_values' table");
    return 1; /* error */
  }
	lua_pop(L, 1);
  lua_close(L);

  /* Start listening to SV messages - starts a new receiver background thread */
  SVReceiver_start(SV_receiver);

  if (SVReceiver_isRunning(SV_receiver)) {
    signal(SIGINT, sigint_handler);

    while (running){ /* infinite loop */
         Thread_sleep(1000);
    }
    /* Stop listening to SV messages */
    SVReceiver_stop(SV_receiver);
  }
  else {
    printf("Failed to start SV subscriber. Reason can be that the Ethernet interface doesn't exist or root permission are required.\n");
  }
  
  /* Cleanup and free resources */
  SVReceiver_destroy(SV_receiver);
  //munmap(ptr, length); // needed ?
  //close(fd);
  //shm_unlink(name); //needed ?

  return 0;
}
#endif
