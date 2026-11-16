
#include <unistd.h>
#include <signal.h>

#include <stdbool.h> // For `true` (`1`) and `false` (`0`) macros in C
#include <stdint.h>  // For `uint8_t`, `int8_t`, etc.
#include <stdio.h>   // For `printf()`
#include <string.h>  // `strerror()`

// Local includes
#include "timinglib.h"
#include "sv_publisher.h"
#include "hal_ethernet.h"
#include "hal_socket.h"

// Linux includes
#include <pthread.h>

#include <math.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int running = 0;
static int smp_cnt = 0;
static int ptp_sync = 0;
static int ptp_2_steps = 0;

int voltageA[80];
int voltageB[80];
int voltageC[80];
int voltageN[80];
int currentA[80];
int currentB[80];
int currentC[80];
int currentN[80];
int noise[13];

struct sv_param {
  char *interface;
  char *svID;
};

void handle_signal(int signal) {
  printf("Signal received: %d\n", signal);
  running = 0;
}
void * pthread_ptp(void * argument) {
  struct sv_param *param = argument;
  if (!argument) return (void*)"Error in param";

  EthernetSocket sock  = Ethernet_createSocket(param->interface, NULL);
  if (!sock) return (void*)"error in socket";

  Ethernet_setProtocolFilter(sock, 0x88f7);

  EthernetHandleSet hs = EthernetHandleSet_new();
  EthernetHandleSet_addSocket(hs, sock);
  uint8_t buffer[1518], msg_type = 2;
  struct timespec ts;
  uint64_t sync_ns;

  while (running){
    switch (EthernetHandleSet_waitReady(hs, 100)){
      case -1: printf("hs fail"); break;
      case 0: break;
      default:{
        int packet_size = Ethernet_receivePacket(sock, buffer, 1518);
        //printf("%d\n", packet_size);
        if (packet_size > 57) {
          if (buffer[20] & 2) ptp_2_steps = 1;
          msg_type = buffer[14];
          if(msg_type == 0 && ptp_2_steps){ //sync message
            if(clock_gettime(CLOCK_MONOTONIC, &ts) == 0){
              sync_ns = SEC_TO_NS(ts.tv_sec) + ts.tv_nsec; 
            }
          }

          if((msg_type == 0 && !ptp_2_steps) || (msg_type == 0x08)){ // get global time
          //if (buffer[14] == 0x00){// || buffer[14] == 0x08){
            uint64_t corr_ns = 0;
            int i;
            for (i = 0; i < 6; i++){
              corr_ns = corr_ns << 8 | buffer[22 + i];
            }
            uint64_t sec = 0;
            for (i = 0; i < 6; i++){
              sec = sec << 8 | buffer[48 + i];
            }
            uint64_t ns = 0;
            for (i = 0; i < 4; i++){
              ns = ns << 8 | buffer[54 + i];
            }
            //ns += corr_ns;
            //printf("sync (ns)= %d ", ns);
            ns += SEC_TO_NS(sec % 10);
            if(ptp_2_steps) {
              if(clock_gettime(CLOCK_MONOTONIC, &ts) == 0){
                uint64_t delay = SEC_TO_NS(ts.tv_sec) + ts.tv_nsec; 
                //printf("delay=%d\n", delay - sync_ns);
                ns += delay - sync_ns;
              }
            }
            //printf("sync (total)= %lld ", ns);
            //printf("sync (s)= %d\n", sec);
            double i_part;
            smp_cnt = (4800.0 * modf((float) ns / NS_PER_SEC, &i_part)) + 0.5;
            //printf("smpCnt = %d\n", smp_cnt);
            //printf("corr_ns=%llu\tsec=%llu\tns=%llu\tsmp=%d\n", corr_ns, sec, ns, sync);
            ptp_sync = 1;
          }
        }
      }
    }
  }
  Ethernet_destroySocket(sock);
}

void * pthread_task(void * argument) {
  struct sv_param *param = argument;
  if (!argument) return (void*)"Error in param";

  CommParameters parameters = {
    .vlanPriority = 4,
    .vlanId = 0,
    .appId = 0x4000,
    //.srcAddress = {0x00, 0x06, 0x36, 0xc0, 0xca, 0xda},
    .srcAddress = {0x00, 0x26, 0x87, 0xc0, 0xca, 0xda},
    //.srcAddress = {0xc8, 0x31, 0x68, 0xc0, 0xca, 0xda},
    .dstAddress = {0x01, 0x0c, 0xcd, 0x04, 0x00, 0x00}
  };

  SVPublisher svPublisher = SVPublisher_create(&parameters, param->interface);
  if (!svPublisher) return (void*)"error in publisher";

  SVPublisher_ASDU asdu = SVPublisher_addASDU(svPublisher, param->svID, NULL, 40001);
  //SVPublisher_ASDU_setSmpSynch(asdu, 2);

  int amp1 = SVPublisher_ASDU_addINT32(asdu);
  int amp1q = SVPublisher_ASDU_addQuality(asdu);
  int amp2 = SVPublisher_ASDU_addINT32(asdu);
  int amp2q = SVPublisher_ASDU_addQuality(asdu);
  int amp3 = SVPublisher_ASDU_addINT32(asdu);
  int amp3q = SVPublisher_ASDU_addQuality(asdu);
  int amp4 = SVPublisher_ASDU_addINT32(asdu);
  int amp4q = SVPublisher_ASDU_addQuality(asdu);

  int vol1 = SVPublisher_ASDU_addINT32(asdu);
  int vol1q = SVPublisher_ASDU_addQuality(asdu);
  int vol2 = SVPublisher_ASDU_addINT32(asdu);
  int vol2q = SVPublisher_ASDU_addQuality(asdu);
  int vol3 = SVPublisher_ASDU_addINT32(asdu);
  int vol3q = SVPublisher_ASDU_addQuality(asdu);
  int vol4 = SVPublisher_ASDU_addINT32(asdu);
  int vol4q = SVPublisher_ASDU_addQuality(asdu);

  SVPublisher_ASDU_setSmpCntWrap(asdu, 4800);
  //SVPublisher_ASDU_setRefrTm(asdu, 2);


  SVPublisher_setupComplete(svPublisher);


  //const char* thread_name = (const char*)argument;

  // =============================================================================================
  // SET LOOP PERIOD (FREQUENCY) HERE!
  //    10 us ( 0.01 ms) --> 100 KHz
  //   100 us ( 0.10 ms) -->  10 KHz
  //  1000 us ( 1.00 ms) -->   1 KHz
  // 10000 us (10.00 ms) --> 100 Hz
  const uint64_t PERIOD_US = 208;
  // =============================================================================================
  // Seed the last wake time with the current time.

  //uint64_t last_wake_time_us = micros();
  uint64_t last_wake_time_ns = nanos();
  //printf("thread_name = %s\n", thread_name);
  printf("loop period = %lu ns (%lu us); freq = %.1f Hz\n",
         US_TO_NS(PERIOD_US), PERIOD_US, 1.0/US_TO_SEC((double)PERIOD_US));


  Quality q = QUALITY_VALIDITY_GOOD;

  int vol = (int) (80000.f * sqrt(2));
  int amp = 750;
  int corr_cnt;
  float phaseAngle = 0.15f;

  for(int i = 0; i < 80; i++){
    double angleA = (2 * M_PI / 80) * i;
    double angleB = (2 * M_PI / 80) * i - ( 2 * M_PI / 3);
    double angleC = (2 * M_PI / 80) * i - ( 4 * M_PI / 3);

    voltageA[i] = (vol * sin(angleA)) * 100;
    voltageB[i] = (vol * sin(angleB)) * 100;
    voltageC[i] = (vol * sin(angleC)) * 100;
    voltageN[i] = voltageA[i] + voltageB[i] + voltageC[i];

    currentA[i] = (amp * sin(angleA - phaseAngle)) * 1000;
    currentB[i] = (amp * sin(angleB - phaseAngle)) * 1000;
    currentC[i] = (amp * sin(angleC - phaseAngle)) * 1000;
    currentN[i] = currentA[i] + currentB[i] + currentC[i];
  }
  // Seed the random number generator with current time 
  srand(time(0));
  // Fill the array with random numbers in range [-10, 10]
  for (int i = 0; i < 13; i++) {
    noise[i] = ((rand() % 20) - 10) * 1000;
  }
  sleep_ms( 3000);

  int sampleCount = smp_cnt;
  int np1 = 0, np2 = 2, np3 = 1, np4 = 3;

  while (running) {
    if (ptp_sync){
      ptp_sync = 0;
      corr_cnt = sampleCount - smp_cnt;
      if (corr_cnt != 0){
        printf("Internal smpCnt=%d, From PTP=%d\n", sampleCount, smp_cnt);
        if (abs(corr_cnt) > 5) {
          sampleCount = smp_cnt;
          corr_cnt = 0;
          printf("Force correction\n");
        }
      }
    }
    // Wait for the next cycle.

    //sleep_until_us(&last_wake_time_us, PERIOD_US);
    sleep_until_ns(&last_wake_time_ns, 208334 + (corr_cnt * 20));


    /* update measurement values */
    int samplePoint = sampleCount % 80;


    // -----------------------------------------------------------------------------------------
    // Perform whatever action you want here at this fixed interval.
    // -----------------------------------------------------------------------------------------


    SVPublisher_ASDU_setINT32(asdu, amp1, currentA[samplePoint] + noise[np2]);
    SVPublisher_ASDU_setQuality(asdu, amp1q, q);
    SVPublisher_ASDU_setINT32(asdu, amp2, currentB[samplePoint] + noise[np3]);
    SVPublisher_ASDU_setQuality(asdu, amp2q, q);
    SVPublisher_ASDU_setINT32(asdu, amp3, currentC[samplePoint] + noise[np1]);
    SVPublisher_ASDU_setQuality(asdu, amp3q, q);
    SVPublisher_ASDU_setINT32(asdu, amp4, currentN[samplePoint]);
    SVPublisher_ASDU_setQuality(asdu, amp4q, q);

    SVPublisher_ASDU_setINT32(asdu, vol1, voltageA[samplePoint] + 10*noise[np4]);
    SVPublisher_ASDU_setQuality(asdu, vol1q, q);
    SVPublisher_ASDU_setINT32(asdu, vol2, voltageB[samplePoint] - 10*noise[np1]);
    SVPublisher_ASDU_setQuality(asdu, vol2q, q);
    SVPublisher_ASDU_setINT32(asdu, vol3, voltageC[samplePoint] - 10*noise[np2]);
    SVPublisher_ASDU_setQuality(asdu, vol3q, q);
    SVPublisher_ASDU_setINT32(asdu, vol4, voltageN[samplePoint]);
    SVPublisher_ASDU_setQuality(asdu, vol4q, q);

    //SVPublisher_ASDU_setRefrTmNs(asdu, Hal_getTimeInNs());
    // trapaça
    //int trick = sampleCount - 6;
    //if (trick < 0) trick = 4799 + trick;
    SVPublisher_ASDU_setSmpCnt(asdu, (uint16_t) sampleCount);

    SVPublisher_publish(svPublisher);

    sampleCount = ((sampleCount + 1) % 4800);
    np1 = (np1 +1) % 13;
    np2 = (np2 +1) % 13;
    np3 = (np3 +1) % 13;
    np4 = (np4 +1) % 13;

  }
  SVPublisher_destroy(svPublisher);
  return (void*)"Done!";
}

int main(int argc, char** argv){
  struct sv_param param;

  if (argc > 1)
    param.interface = argv[1];
  else
    param.interface = "eth0";

  param.svID = "SIPMU0103";


  signal(SIGINT, handle_signal); // Register signal handler for SIGINT

  printf("Activating realtime scheduler.\n");
  use_realtime_scheduler();

  printf("Starting pthread at fixed interval using `sleep_until_us()`.\n\n");

  pthread_t thread, ptp_r;
  //const char thread_name[] = "some thread name"; // this can really be ANY argument

  int retcode = pthread_create(&thread, NULL, pthread_task, (void*)&param);
  running = 1;
  if (retcode != 0){
    printf("Failed to create pthread. retcode = %i: %s\n", retcode, strerror(retcode));
  }

  retcode = pthread_create(&ptp_r, NULL, pthread_ptp, (void*)&param);
  if (retcode != 0){
    printf("Failed to create ptp. retcode = %i: %s\n", retcode, strerror(retcode));
  }


  printf("Waiting for signal...\n");
  pause(); // Suspend program execution until a signal arrives
  printf("Program resumed after signal.\n");

  const char * return_message;
  retcode = pthread_join(thread, (void**)&return_message);
  if (retcode != 0)
  {
    printf("Failed to join (terminate) pthread. retcode = %i: %s\n",
           retcode, strerror(retcode));
  }

  printf("\nFinal message from thread = %s\n", return_message);

  return 0;
}
