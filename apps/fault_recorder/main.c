/*

compile:
gcc emb_server.c civetweb.c -I. -Iinclude -Llib -DNO_SSL -llua -lm -o emb_server
 */


#include <unistd.h>

#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include <unistd.h>
#include <fcntl.h>

#include <pthread.h>
#include "hal_thread.h"
#include <signal.h>

/* shared memory */
#include <sys/mman.h>

#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
#include "timinglib.h"

#define MAX_SV 100
#define MAX_DS 20

#define MAX_GOOSE 100
#define MAX_GOOSE_DS 32
#define GOOSE_BUF_SIZE 1000

struct trig_ds_cond {
  uint8_t inv;
  uint8_t trig;
};

struct trig_stream_cond {
  int ds_size;
  struct trig_ds_cond ds[GOOSE_BUF_SIZE];
};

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


struct SV_stream{
  char name[25];
  int AppId;
  int ds_size;
  int ds_idx[MAX_DS];
  int payload_size;
  int smp_max;
  int buf_max;
  int32_t *data;
  int32_t *pos;
  int lock;
};

typedef struct {
    int sample_idx; 
    int value;      
} DigitalEvent;


int sv_streams_len = 0;
struct SV_stream sv_streams[MAX_SV];

int gooses_len = 0;
struct goose_stream * gooses[MAX_GOOSE];
struct trig_stream_cond trig_conds[MAX_GOOSE];

lua_State *L;

int num_analog = 0;
int num_digital = 0;
int buf_s = 2;
int total_samples = 9600;
double sample_rate = 4800.0;
int *num_events_per_channel = NULL; 
DigitalEvent **digital_events = NULL; 
/* ------------------------------------------------------------------------- */
/* STRING DO SCRIPT LUA (C89) - INTEGRADO COM TABELA EXTERNA DE CONFIGURAÇÃO */
/* ------------------------------------------------------------------------- */
const char* lua_comtrade_script = 
"function salvar_comtrade(timestamp_final_ms, timestamp_inicial_ms, digitais_transicoes, frequencia_amostragem, total_amostras)\n"
"  local seg_totais = math.floor(timestamp_inicial_ms / 1000)\n"
"  local msec = math.floor(timestamp_inicial_ms % 1000)\n"
"  local t = os.date(\"!*t\", seg_totais)\n"
"  local sufixo_tempo = string.format(\"%04d_%02d_%02d-%02d%02d%02d_%03d\", t.year, t.month, t.day, t.hour, t.min, t.sec, msec)\n"
"  local nome_cfg = sufixo_tempo .. \".cfg\"\n"
"  local nome_dat = sufixo_tempo .. \".dat\"\n"
"  --local timestamp_final_ms = timestamp_inicial_ms + ((total_amostras - 1) / frequencia_amostragem) * 1000\n"
"  local t_fim = os.date(\"!*t\", math.floor(timestamp_final_ms / 1000))\n"
"  local msec_fim = math.floor(timestamp_final_ms % 1000)\n"
"  local str_data_ini = string.format(\"%02d/%02d/%04d,%02d:%02d:%02d.%06d\", t.day, t.month, t.year, t.hour, t.min, t.sec, msec * 1000)\n"
"  local str_data_fim = string.format(\"%02d/%02d/%04d,%02d:%02d:%02d.%06d\", t_fim.day, t_fim.month, t_fim.year, t_fim.hour, t_fim.min, t_fim.sec, msec_fim * 1000)\n"
"  --local num_analog = #analogicos\n"
"  local num_analog, _ = canais_analog:size()\n"
"  local num_digital = #digitais_transicoes\n"
"  \n"
"  -- Recupera metadados da tabela de configuracao lida anteriormente ou cria fallback\n"
"  local cfg_ext = canais_config or {}\n"
"  local analog_meta = cfg_ext.analogicos or {}\n"
"  local digital_meta = cfg_ext.digitais or {}\n"
"  \n"
"  local analog_cfg = {}\n"
"  local fatores = {}\n"
"  local get = canais_analog.get\n"
"  for i = 1, num_analog do\n"
"    --local canal = analogicos[i]\n"
"    --local min_val = canal[1] or 0.0\n"
"    --local max_val = canal[1] or 0.0\n"
"    local min_val = get(canais_analog, i, 1)\n"
"    local max_val = get(canais_analog, i, 1)\n"
"    for s = 1, total_amostras do\n"
"      --local v = canal[s] or 0.0\n"
"      local v = get(canais_analog, i, s)\n"
"      if v < min_val then min_val = v end\n"
"      if v > max_val then max_val = v end\n"
"    end\n"
"    local ganho, offset\n"
"    if max_val == min_val then ganho = 1.0; offset = min_val\n"
"    else ganho = (max_val - min_val) / 65534; offset = (max_val + min_val) / 2 end\n"
"    fatores[i] = {ganho = ganho, offset = offset}\n"
"    \n"
"    local m = analog_meta[i] or {}\n"
"    local nome = m.nome or string.format(\"ChA_%d\", i)\n"
"    local fase = m.fase or \"\"\n"
"    local unidade = m.unidade or \"V\"\n"
"    analog_cfg[i] = string.format(\"%d,%s,%s,,%s,%f,%f,0.0,-32768,32767,1.0,1.0,S\", i, nome, fase, unidade, ganho, offset)\n"
"  end\n"
"  local cfg = {}\n"
"  table.insert(cfg, \"Subestacao Teste,Dispositivo IED,1999\")\n"
"  table.insert(cfg, string.format(\"%d,%dA,%dD\", num_analog + num_digital, num_analog, num_digital))\n"
"  for i = 1, num_analog do table.insert(cfg, analog_cfg[i]) end\n"
"  for i = 1, num_digital do\n"
"    local m = digital_meta[i] or {}\n"
"    local nome = m.nome or string.format(\"ChD_%d\", i)\n"
"    local fase = m.fase or \"\"\n"
"    local ccbm = m.ccbm or \"\"\n"
"    table.insert(cfg, string.format(\"%d,%s,%s,%s,0\", i, nome, fase, ccbm))\n"
"  end\n"
"  table.insert(cfg, \"60\")\n"
"  table.insert(cfg, \"1\")\n"
"  table.insert(cfg, string.format(\"%f,%d\", frequencia_amostragem, total_amostras))\n"
"  table.insert(cfg, str_data_ini)\n"
"  table.insert(cfg, str_data_fim)\n"
"  table.insert(cfg, \"BINARY\")\n"
"  table.insert(cfg, \"1\")\n"
"  local f_cfg = io.open(nome_cfg, \"w\")\n"
"  f_cfg:write(table.concat(cfg, \"\\n\") .. \"\\n\")\n"
"  f_cfg:close()\n"
"  local f_dat = io.open(nome_dat, \"wb\")\n"
"  local estado_digital = {}\n"
"  for d = 1, num_digital do\n"
"    estado_digital[d] = digitais_transicoes[d] or 0\n"
"  end\n"
"  local palavras_digitais = math.ceil(num_digital / 16)\n"
"  for s = 1, total_amostras do\n"
"    for d = 1, num_digital do\n"
"      if digitais_transicoes[d][s] ~= nil then estado_digital[d] = digitais_transicoes[d][s] end\n"
"    end\n"
"    local tempo_offset_us = math.floor(((s - 1) / frequencia_amostragem) * 1000000)\n"
"    f_dat:write(string.pack(\"<I4I4\", s, tempo_offset_us))\n"
"    for a = 1, num_analog do\n"
"      --local v_real = analogicos[a][s] or 0.0\n"
"      local v_real = get(canais_analog, a, s)\n"
"      local f = fatores[a]\n"
"      local v_int = math.floor(((v_real - f.offset) / f.ganho) + 0.5)\n"
"      v_int = math.max(-32768, math.min(32767, v_int))\n"
"      f_dat:write(string.pack(\"<i2\", v_int))\n"
"    end\n"
"    for p = 1, palavras_digitais do\n"
"      local palavra = 0\n"
"      for bit = 0, 15 do\n"
"        local d_idx = (p - 1) * 16 + bit + 1\n"
"        if d_idx <= num_digital and estado_digital[d_idx] == 1 then\n"
"          palavra = palavra + (1 << bit)\n"
"        end\n"
"      end\n"
"      f_dat:write(string.pack(\"<I2\", palavra))\n"
"    end\n"
"  end\n"
"  f_dat:close()\n"
"  print(\"\\n[LUA] Arquivos COMTRADE salvos com sucesso: \" .. sufixo_tempo .. \".cfg/.dat\")\n"
"end\n";

static int running = 1, recording = 0;
int pre_fault_ms = 300;

int cur_pos_sv[MAX_SV];
int first_pos_sv[MAX_SV];
int cur_pos_goose[MAX_GOOSE];
int first_pos_goose[MAX_GOOSE];
struct timespec trigger_t;
struct timespec first_t;

/* ---------------------------------------------------- */
/* definição de matriz eficiente para leitura em Lua */
/* a matriz poderá ser criada uma vez e atualizada constantemente */

typedef struct {
  int rows;
  int cols;
  double *data;
} Matrix;

Matrix *matrix_create(int rows, int cols) {
  Matrix *m = malloc(sizeof(Matrix));
  m->rows = rows;
  m->cols = cols;
  m->data = calloc(
    (size_t)rows * cols, sizeof(double));
  return m;
}

void matrix_destroy(Matrix *m){
  free(m->data);
  free(m);
}

static inline double *
matrix_at(Matrix *m, int row, int col) {
  return &m->data[
    (size_t)row * m->cols + col
  ];
}
// *matrix_at(m, 10, 20) = 123.45;

typedef struct {
  Matrix *matrix;
} MatrixHandle;

static MatrixHandle *
check_matrix(lua_State *L, int idx) {
  return luaL_checkudata(L, idx, "Matrix");
}

static int l_matrix_get(lua_State *L) {
  MatrixHandle *h = check_matrix(L, 1);
  int row = luaL_checkinteger(L, 2);
  int col = luaL_checkinteger(L, 3);
  Matrix *m = h->matrix;
  luaL_argcheck(L,
    row >= 1 && row <= m->rows,
    2, "row out of range");
  luaL_argcheck(L,
    col >= 1 && col <= m->cols,
    3,"column out of range");

  size_t index =
    (size_t)(row - 1) * m->cols +
    (col - 1);

  lua_pushnumber(L,m->data[index]);
  return 1;
}

static int l_matrix_size(lua_State *L) {
  MatrixHandle *h = check_matrix(L, 1);
  lua_pushinteger(L, h->matrix->rows);
  lua_pushinteger(L, h->matrix->cols);
  return 2;
}

static const luaL_Reg matrix_methods[] = {
  {"get",  l_matrix_get},
  {"size", l_matrix_size},
  {NULL, NULL}
};

void register_matrix(lua_State *L) {
  luaL_newmetatable(L, "Matrix");
  lua_newtable(L);
  luaL_setfuncs(L, matrix_methods, 0);
  lua_setfield(L, -2, "__index");
  lua_pop(L, 1);
}

void push_matrix(lua_State *L, Matrix *m){
  MatrixHandle *h =
    lua_newuserdatauv(L, sizeof(MatrixHandle), 0);
  h->matrix = m;
  luaL_getmetatable(L, "Matrix");
  lua_setmetatable(L, -2);
}

/*
register_matrix(L);

push_matrix(L, m);
lua_setglobal(L, "M");


local get = M.get
local rows, cols = M:size()

for i = 1, rows do
    for j = 1, cols do
        local v = get(M, i, j)
        -- processamento
    end
end
*/
/* ---------------------------------------------------- */


Matrix *canais_analog = NULL;

double diff_ms(struct timespec start_time, struct timespec end_time) {
    double sec = (double)(end_time.tv_sec - start_time.tv_sec) * 1000.0;
    double nanosec = (double)(end_time.tv_nsec - start_time.tv_nsec) / 1000000.0;
    return sec + nanosec;
}

int64_t diff_samples(struct timespec start_time, struct timespec end_time, int64_t sample_rate_hz) {
    // 1. Calcula a diferença total em nanossegundos
    int64_t diff_ns = (int64_t)(end_time.tv_sec - start_time.tv_sec) * 1000000000LL 
                    + (int64_t)(end_time.tv_nsec - start_time.tv_nsec);

    // 2. Multiplica pela frequência e divide por 10^9 (truncando as casas decimais)
    return (diff_ns * sample_rate_hz) / 1000000000LL;
}

int timespec_lt(const struct timespec *a, const struct timespec *b) {
  if (a->tv_sec < b->tv_sec) return 1;
  if (a->tv_sec > b->tv_sec) return 0;
  return a->tv_nsec < b->tv_nsec;
}

void get_start_t(struct timespec trigger_time,
  struct timespec *start_time, uint32_t millis) {
  // Calcular o tempo inicial do intervalo
  start_time->tv_sec = trigger_time.tv_sec;
  start_time->tv_nsec = trigger_time.tv_nsec;
  start_time->tv_nsec -= millis * 1000000;
  
  // Ajustar se nanosegundos ficarem negativos
  while (start_time->tv_nsec < 0) {
    start_time->tv_sec -= 1;
    start_time->tv_nsec += 1000000000;
  }
}

int find_buffer_position(struct goose_stream *stream, struct timespec *start_time) {
  
  // Buscar no buffer circular - ordem cronológica (mais recente primeiro)
  int index = stream->pos - 1;
  
  // Percorrer do mais recente ao mais antigo
  for (int i = 0; i < GOOSE_BUF_SIZE; i++) {
    // Calcular índice correto no buffer circular
    //index = stream->pos - i;
    
    if (index < 0) index += GOOSE_BUF_SIZE;
    if (!(index < GOOSE_BUF_SIZE)) index -= GOOSE_BUF_SIZE;
    struct timespec *data_time = &stream->data[index].t;
    
    // Verificar se data_time está dentro do intervalo [start_time, trigger_time]
    // Otimização: se data_time < start_time, paramos (já passamos do intervalo)
    if (timespec_lt(data_time, start_time)) {
      break;
    }
    index--;
  }
  
  // Se não encontrar, retornar posição atual
  return index;
}






void sigint_handler(int signalId)
{
  running = 0;
}

void c_export_comtrade(lua_State *L,
                        DigitalEvent **digital_events, const int *num_events_per_channel, int num_digital_channels,
                        double sample_rate, int total_samples) 
{
  int i, s;
  double trigger_ms = (double)trigger_t.tv_sec * 1000.0 + (double)trigger_t.tv_nsec / 1000000.0;
  double first_ms = (double)first_t.tv_sec * 1000.0 + (double)first_t.tv_nsec / 1000000.0;

  lua_getglobal(L, "salvar_comtrade");
  if (!lua_isfunction(L, -1)) {
    fprintf(stderr, "Erro C API: Funcao 'salvar_comtrade' nao encontrada.\n");
    return;
  }

  lua_pushnumber(L, trigger_ms);
  lua_pushnumber(L, first_ms);
  

  /* Monta canais Digitais
  lua_createtable(L, num_digital_channels, 0);
  for (i = 0; i < num_digital_channels; i++) {
    lua_createtable(L, 0, num_events_per_channel[i]); 
    for (s = 0; s < num_events_per_channel[i]; s++) {
      DigitalEvent ev = digital_events[i][s];
      lua_pushinteger(L, ev.value);
      lua_rawseti(L, -2, ev.sample_idx);
    }
    lua_rawseti(L, -2, i + 1);
  } */

  /* Monta canais Digitais */
  lua_createtable(L, 0, 0);
  int n_dig = 0;
  for(int j = 0; j < gooses_len; j++){
    int index = first_pos_goose[j];
    // Percorrer do mais recente ao mais antigo
    for (int i = 0; i < GOOSE_BUF_SIZE; i++) {
      // Calcular índice correto no buffer circular
      
      if (index < 0) index += GOOSE_BUF_SIZE;
      if (!(index < GOOSE_BUF_SIZE)) index -= GOOSE_BUF_SIZE;
      struct timespec data_time = gooses[j]->data[index].t;
      int64_t pos = 1;
      if (i > 0) pos = diff_samples(first_t, data_time, sample_rate) + 1;
      if (pos <= total_samples){
        for(int k = 0; k < gooses[j]->ds_size; k++) {
          uint8_t v = gooses[j]->data[index].ds[k];
          if (i == 0) {
            lua_createtable(L, 0, 0); 
            lua_rawseti(L, -2, n_dig + k + 1);
          }
          lua_geti (L, -1, n_dig + k + 1);
          lua_pushinteger(L, v);
          lua_rawseti(L, -2, pos);
          lua_pop(L, 1);
        }
      }
      // Verificar se data_time está dentro do intervalo [start_time, trigger_time]
      // Otimização: se data_time < start_time, paramos (já passamos do intervalo)
      if (index == gooses[j]->pos) {
        break;
      }
      index++;
    }
      n_dig += gooses[j]->ds_size;
  }
  lua_pushnumber(L, sample_rate);
  lua_pushinteger(L, total_samples);

  if (lua_pcall(L, 5, 0, 0) != LUA_OK) {
    fprintf(stderr, "Erro de Execucao no Lua: %s\n", lua_tostring(L, -1));
    lua_pop(L, 1);
  }
}
void record (){
  int curr_ch = 0;
	for(int i = 0; i < sv_streams_len; i++){
    int32_t pos = *(sv_streams[i].pos);
		for(int j = 0; j < sv_streams[i].ds_size; j++){
      for(int k = 0; k < sv_streams[i].buf_max; k++){
        int buf_pos = pos + k;
        if (buf_pos < 0) buf_pos += sv_streams[i].buf_max;
        if (!(buf_pos < sv_streams[i].buf_max)) buf_pos -= sv_streams[i].buf_max;
        int idx = buf_pos * sv_streams[i].ds_size + j;
        /* construct analog matrix in memory */
        // ------ melhorar a escala por corrente ou tensão
        *matrix_at(canais_analog, curr_ch, k) = 0.001 * sv_streams[i].data[idx];
      }
      curr_ch++;
    }
  }
/*  num_events_per_channel[0] = 2;
  num_events_per_channel[1] = 2;
  digital_events[0][0].sample_idx = 1;   digital_events[0][0].value = 0;
  digital_events[0][1].sample_idx = 450; digital_events[0][1].value = 1;

  digital_events[1][0].sample_idx = 1;   digital_events[1][0].value = 1;
  digital_events[1][1].sample_idx = 600; digital_events[1][1].value = 0;
*/
  c_export_comtrade(L, digital_events, num_events_per_channel, num_digital, sample_rate, total_samples);



}

void * pthread_task(void * argument) {
  int goose_idx = *((int *) argument);
  struct goose_stream * stream = gooses[goose_idx];
  struct trig_stream_cond cond = trig_conds[goose_idx];
  
  pthread_mutex_lock(&(stream->mutex));
  printf("pos=%d\n", stream->pos); 
  int32_t last_pos = stream->pos; 
  while (last_pos == stream->pos && running) {
    pthread_cond_wait(&(stream->cond), &(stream->mutex));
    if (!running) {
      pthread_mutex_unlock(&(stream->mutex));
      return (void*)"Done!";
    }
    else if (recording) {
      last_pos = stream->pos; /* ignora se estiver no processo de gravação */
    }
    else if (last_pos != stream->pos) {
      last_pos = stream->pos;
      
      for (int i = 0; i < cond.ds_size; i++) {
        uint8_t d = stream->data[last_pos].ds[i];
        //printf("[%d]=%d(%d,%d)\n", i, d, cond.ds[i].inv, cond.ds[i].trig);
        if (cond.ds[i].inv) d = !d;
        if (d && cond.ds[i].trig) { /* !!!! disparo detectado !!!! */
          recording = 1;
          pthread_mutex_unlock(&(stream->mutex)); /* desbloqueia para outros processos enquanto espera */
          
          /* salva as posições atuais dos streams */
          for(int j = 0; j < sv_streams_len; j++){
            cur_pos_sv[j] = *(sv_streams[j].pos);
          }
          for(int j = 0; j < gooses_len; j++){
            cur_pos_goose[j] = gooses[j]->pos;
          }
          
          /* tempo atual do disparo */
          trigger_t.tv_sec = 1774831200; 
          trigger_t.tv_nsec = 0;
          if (clock_gettime(CLOCK_REALTIME, &trigger_t) == -1) {
            trigger_t.tv_sec = time(NULL);
            trigger_t.tv_nsec = 0;
          }
          
          /* calcula o tempo da primeira amostra */
          get_start_t(trigger_t, &first_t, pre_fault_ms);
          
          
          /* pega as posições iniciais para registro */
          int sv_pre_smp = (pre_fault_ms * sample_rate)/1000;
          for(int j = 0; j < sv_streams_len; j++){
            first_pos_sv[j] = cur_pos_sv[j] - sv_pre_smp;
            if (first_pos_sv[j] < 0) first_pos_sv[j] += sv_streams[i].buf_max;
            if (!(first_pos_sv[j] < sv_streams[i].buf_max)) first_pos_sv[j] -= sv_streams[i].buf_max;
          }
          for(int j = 0; j < gooses_len; j++){
            first_pos_goose[j] = find_buffer_position(gooses[j], &first_t);
          }
          
          
          
          
          printf("!!!!!!!!! Disparo !!!!!!!!!!!!\n");
          for(int j = 0; j < sv_streams_len; j++){
            printf("sv pre_pos=%d, trigger_pos=%d\n", first_pos_sv[j], cur_pos_sv[j]);
          }
          for(int j = 0; j < gooses_len; j++){
            printf("goose pre_pos=%d, trigger_pos=%d\n", first_pos_goose[j], cur_pos_goose[j]);
          }
          
          sleep_ms( 1700);
          record();
          printf("---- COMTRADE Gravado -------\n");
          
          recording = 0;
          pthread_mutex_lock(&(stream->mutex)); /* bloqueia novamente para reiniciar o laço */
          last_pos = stream->pos;
          break;
        }
      }
    }
  }
  pthread_mutex_unlock(&(stream->mutex));
  //record();
  return (void*)"Done!";
}

/* Aux function for qsort */
int comp_asc(const void *a, const void *b) {
    int val_a = *(int *)a;
    int val_b = *(int *)b;
    return (val_a > val_b) - (val_a < val_b); /* avoid overflow */
}

int main(int argc, char *argv[]) {
  char *config_file;
  
  if (argc > 1) {
    printf("Config file: %s\n", argv[1]);
    config_file = argv[1];
  }
  else {
    printf("Using default config file - sv_config.lua\n");
    config_file = "sv_config.lua";
  }
 
  /* Start Lua interpreter */
  L = luaL_newstate(); /* opens Lua */
  luaL_openlibs(L); /* opens the standard libraries */
  const char *lfuncs =
    "function table_to_json(tbl)\n"
    "  local result = {}\n"
    "  for key, value in pairs(tbl) do\n"
    "    local formatted_value = type(value) == 'table' and "
    "table_to_json(value) or string.format('\\\"%s\\\"', tostring(value))\n"
    "    table.insert(result, string.format('\\\"%s\\\":%s', key, formatted_value))\n"
    "  end\n"
    "  return '{' .. table.concat(result, ',') .. '}'\n"
    "end\n"

    "function get_streams (tbl)\n"
    "  local result = {}\n"
    "  for key, value in pairs(tbl) do\n"
    "    result[value] = sampled_values[value]\n"
    "  end\n"
    "  return table_to_json(result)\n"
    "end\n";
		luaL_dostring(L, lfuncs);
  

    /* 2. Carrega a string do engine COMTRADE */
    if (luaL_dostring(L, lua_comtrade_script) != LUA_OK) {
        fprintf(stderr, "Erro ao carregar script de engine Lua: %s\n", lua_tostring(L, -1));
        lua_close(L);
        return 1;
    }

  /* -------------------- parse config file  -------------------*/
  /* execute Lua config file */
  if (luaL_loadfile(L, config_file) || lua_pcall(L, 0, 0, 0)){
    printf("cannot run config. file: %s", lua_tostring(L, -1));
    return 1; /* error */
  }
	lua_getglobal(L, "sampled_values");
	if (lua_istable(L, -1)){
		
		/* iterate over table */
		lua_pushnil(L);  /* first key */
		while (lua_next(L, -2) != 0) { /* table index are shifted*/
			/* uses 'key' (at index -2) and 'value' (at index -1) */
			
			if (lua_istable(L, -1) && sv_streams_len < MAX_SV - 1){
        int ok = 1;
        lua_getfield(L, -1, "AppId");
        if (lua_isinteger(L, -1)){
          sv_streams[sv_streams_len].AppId = lua_tointeger(L, -1);
          ok &= 1;
        } else ok = 0;
        lua_pop(L, 1);

        lua_getfield(L, -1, "samples_sec");
        if (lua_isinteger(L, -1)){
          sv_streams[sv_streams_len].smp_max = lua_tointeger(L, -1);
        } else sv_streams[sv_streams_len].smp_max = 4800;
        lua_pop(L, 1);
        
        lua_getfield(L, -1, "seconds");
        if (lua_isinteger(L, -1)){
          sv_streams[sv_streams_len].buf_max = lua_tointeger(L, -1) *
            sv_streams[sv_streams_len].smp_max;
        } else sv_streams[sv_streams_len].buf_max =
           2 * sv_streams[sv_streams_len].smp_max;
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
                  sv_streams[sv_streams_len].ds_idx[ds_size] = idx * 8;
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
            qsort(sv_streams[sv_streams_len].ds_idx, ds_size, sizeof(int), comp_asc);
            sv_streams[sv_streams_len].ds_size = ds_size;
            sv_streams[sv_streams_len].payload_size = max * 8 + 8;
          }
        }
        else ok = 0;
        //lua_pop(L, 1);
        
        if (ok) {
          sv_streams[sv_streams_len].lock = 0;
          
          /* shared memory config */
          int oflags = O_RDONLY;
	        int length = (1 + sv_streams[sv_streams_len].buf_max * sv_streams[sv_streams_len].ds_size) * sizeof(int32_t);
	        char name[40] = "/sv_subscriber.";
          memset(sv_streams[sv_streams_len].name, 0, 25);
          strncpy(sv_streams[sv_streams_len].name, lua_tostring(L, -2), 25);
          strncat(name, sv_streams[sv_streams_len].name, 25);
	        int fd = shm_open(name, oflags, 0644 );
          if (fd >= 0) {
            int32_t *ptr = (int32_t *) mmap(NULL, length, PROT_READ, MAP_SHARED, fd, 0);
            sv_streams[sv_streams_len].pos = &ptr[0];
            sv_streams[sv_streams_len].data = &ptr[1];

            printf("stream name: %s, dataSet size: %d\n", name, sv_streams[sv_streams_len].ds_size);
            
            sv_streams_len++;
          }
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


  /* shared memory config */
  int oflags = O_RDONLY;
  char name[40] = "/goose_subs.teste";
  //memset(streams[streams_len].name, 0, 25);
  //strncpy(streams[streams_len].name, lua_tostring(L, -2), 25);
  //strncat(name, streams[streams_len].name, 25);
  int fd = shm_open(name, O_RDWR, 0666 );
  if (fd >= 0) {
    gooses[gooses_len] = (struct goose_stream *) mmap(NULL, sizeof(struct goose_stream),
      PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    
    trig_conds[gooses_len].ds_size = 4;
    for (int i = 0; i < trig_conds[gooses_len].ds_size; i++){
      trig_conds[gooses_len].ds[i].inv = 0;
      trig_conds[gooses_len].ds[i].trig = 0;
    }
    // teste
    trig_conds[gooses_len].ds[1].trig = 1;
    //teste
    gooses_len++;
  }

  int i;
  num_analog = 8;  /* Combinando com o config_canais.lua */
  num_digital = 4; /* Combinando com o config_canais.lua */
  buf_s = 2;
  sample_rate = 4800.0;
  total_samples = buf_s * sample_rate;

  /* Aloca canais Analógicos */
  /* -----------melhor */
  canais_analog = matrix_create(num_analog, total_samples);
  register_matrix(L);
  push_matrix(L, canais_analog);
  lua_setglobal(L, "canais_analog");

  /* Configura Eventos Digitais Esparsos */
  num_events_per_channel = (int *)malloc(num_digital * sizeof(int)); 
  digital_events = (DigitalEvent **)malloc(num_digital * sizeof(DigitalEvent *));
  for (i = 0; i < num_digital; i++) {
    digital_events[i] = (DigitalEvent *)malloc(GOOSE_BUF_SIZE * sizeof(DigitalEvent));
  }
  /* 1. Executa ANTES o arquivo de configuração para injetar a tabela 'canais_config' */
  printf("Carregando mapa de canais do arquivo externo...\n");
  if (luaL_dofile(L, "config_canais.lua") != LUA_OK) {
      fprintf(stderr, "Aviso: Nao foi possivel ler 'config_canais.lua'. Usando nomes padrao. Detalhe: %s\n", lua_tostring(L, -1));
      lua_pop(L, 1);
  }
  /* 3. Exporta */
  //signal(SIGINT, sigint_handler);

  //while (running) {
    //Thread_sleep(100);
  //}
  pthread_t thread;
  
  int goose_idx = 0;
  int retcode = pthread_create(&thread, NULL, pthread_task, (void*)&goose_idx);

  if (retcode != 0){
    printf("Failed to create pthread. retcode = %i: %s\n", retcode, strerror(retcode));
  }
  /*
  pthread_mutex_lock(&(gooses[0]->mutex));
  printf("pos=%d\n", gooses[0]->pos); 
  int32_t last_pos = gooses[0]->pos; 
  while (last_pos == gooses[0]->pos) {
      pthread_cond_wait(&(gooses[0]->cond), &(gooses[0]->mutex));
  }
  pthread_mutex_unlock(&(gooses[0]->mutex));
  record();
  */
  printf("Waiting for signal...\n");
  pause(); // Suspend program execution until a signal arrives
  printf("Program resumed after signal.\n");
  const char * return_message;
  retcode = pthread_join(thread, (void**)&return_message);

  /* ---- melhor */
  matrix_destroy(canais_analog);
  
  for (i = 0; i < num_digital; i++) free(digital_events[i]);
  free(digital_events);
	/* Stop the server */
  lua_close(L);
	printf("Server stopped.\n");
	printf("Bye!\n");

	return EXIT_SUCCESS;
}
