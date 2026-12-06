#ifndef ARDUINT_SERIAL_C
#define ARDUINT_SERIAL_C

#include <Windows.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

#include "cmdLineFlags.h"
#include "collection.h"
#include "common.h"
#include "debug.h"
#include "errorHandling.h"
#include "serial.h"
#include "uploader.h"

const char ARDUINO_STARTUP_PW[] = "ArduintVM_v2-JesusLovesYou";

// ola
#define COMM_BUFFER_SIZE 1024
#define ARDUINO_BUFFER_SIZE 255
#define COMM_BUFFER_MAX_TIME 5                              // Milliseconds
#define COMM_BUFFER_OUTPUT_FREQ 1000 / COMM_BUFFER_MAX_TIME // /s
#define MAX_PW_DELAY 1000 // Max wait time for checking password [ms]

typedef struct {
  pthread_t thread;
  bool isRunning;
} ThreadWorker;

volatile bool keepRunning = true;
uint32_t packetIdCounter = 0;
HANDLE commHandle = INVALID_HANDLE_VALUE;

ThreadWorker commHandler;
RingBuffer commBuff;
static pthread_mutex_t commBuffMutex = PTHREAD_MUTEX_INITIALIZER;

static uint64_t unix_time_ms_windows(void) {
  FILETIME ft;
  GetSystemTimePreciseAsFileTime(&ft); /* Windows 8+ / Server 2012+ */

  uint64_t ticks_100ns =
      ((uint64_t)ft.dwHighDateTime << 32) | (uint64_t)ft.dwLowDateTime;

  const uint64_t EPOCH_DIFF_100NS = 116444736000000000ULL;
  if (ticks_100ns < EPOCH_DIFF_100NS) {
    return 0;
  }

  return (ticks_100ns - EPOCH_DIFF_100NS) / 10000ULL;
}

static void handleSerialOpenError(HANDLE hComm) {
  DWORD win32ErrorCode;   // Variable to store error code
  CHAR errorMessage[256]; // Character array to store error messages
  if (hComm == INVALID_HANDLE_VALUE) {
    win32ErrorCode = GetLastError();

    // Turn error code into messages
    FormatMessageA(
        FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL,
        win32ErrorCode, // error codeto be converted ,integer value like 2
        0,              // Language ID (0 = system default)
        errorMessage,   // buffer where the error message will be stored
        sizeof(errorMessage), NULL);
    defaultError("Error opening Arduino COM port: %s\n", errorMessage);
  }
  exit(OPENCOMPORT_ERROR);
}

HANDLE openHandle(char *port) {
  if (strlen(port) < strlen("\\\\.\\COM4")) {
    fprintf(stderr, "(0-0:0-0) %s[Error]: Invalid COM port '%s'.%s\n", COL_RED,
            port, AC_NORMAL);
    exit(2);
  }
  // Create handle with ANSI (8-bit strings)
  HANDLE commHandle =
      CreateFileA(port, // If COM is higher than 9 you must use "\\\\.\\COM10"
                  GENERIC_READ | GENERIC_WRITE,
                  0,             // No sharing
                  NULL,          // No security
                  OPEN_EXISTING, // Open existing port only
                  0,             // Non-overlapped I/O
                  NULL);         // Null for COM devices

  if (commHandle == INVALID_HANDLE_VALUE) {
    handleSerialOpenError(commHandle); // auto-exits program
  } else
    printf("%sOpening serial port succesfull%s\n", COL_GREEN, AC_NORMAL);

  return commHandle;
}

/// @brief Configures timeouts for a single file read
/// @param hComm handle of the file(COM port)
static BOOL setCommTimeoutConfiguration(HANDLE hComm) {
  COMMTIMEOUTS timeouts = {0};       // Zero out the COMMTIMEOUTS structure
  timeouts.ReadIntervalTimeout = 20; // Max time between bytes (ms)
  timeouts.ReadTotalTimeoutMultiplier = 1;  // Per-byte timeout
  timeouts.ReadTotalTimeoutConstant = 50;   // Constant timeout (ms)
  timeouts.WriteTotalTimeoutMultiplier = 1; // Per-byte timeout
  timeouts.WriteTotalTimeoutConstant = 50;  // Constant timeout (ms)
  return SetCommTimeouts(hComm, &timeouts); // finally set the timeouts
}

int configureDCB(HANDLE hComm) {
  DCB DCBStructParameter = {
      0}; // Zero out all the DCB struct members before calling GetCommState()

  DCBStructParameter.DCBlength =
      sizeof(DCBStructParameter); // Get the size of the DCB structure using
                                  // sizeof() update .DCBlength member with that
                                  // size required by GetCommState()
  // Get the current settings for the port hComm
  // and fill it in the DCB_Struct_Parameter struct
  if (!GetCommState(hComm, &DCBStructParameter)) {
    return GETCOMMSTATE_ERROR;
  }
#ifdef STATUS_PRINTING
  else
    printf("\nGetCommState() success");
#endif

  // Fill in the DCB with required settings
  DCBStructParameter.BaudRate = BAUDRATE;
  DCBStructParameter.ByteSize = 8; // Data word length
  DCBStructParameter.Parity = NOPARITY;
  DCBStructParameter.StopBits = ONESTOPBIT;
  DCBStructParameter.fDtrControl = DTR_CONTROL_ENABLE;
  DCBStructParameter.fRtsControl = RTS_CONTROL_ENABLE;

  if (!SetCommState(hComm, &DCBStructParameter)) {
    return SETCOMMSTATE_ERROR;
  }
#ifdef STATUS_PRINTING
  printf("\nSetCommState() success");
#endif

  // Clear out transmit & receive buffers
  if (!PurgeComm(hComm, PURGE_RXCLEAR | PURGE_TXCLEAR)) {
    return PURGECOMMBUF_ERROR;
  }
#ifdef STATUS_PRINTING
  else
    printf("\nPurgeComm() success");
#endif

  // Configure timeouts
  if (!setCommTimeoutConfiguration(hComm)) {
    return SETTIMEOUT_ERROR;
  }
#ifdef STATUS_PRINTING
  else
    printf("\nSetTimeouts() success");
#endif

  return 0;
}

int16_t commGetChar(HANDLE hComm) {
  DWORD bytesRead;
  char receiveDataBuffer[2] = {0};

  // Return -1 in case of error, and -2 in case of no data
  if (!ReadFile(hComm, receiveDataBuffer, 1, &bytesRead, NULL))
    return GETCHAR_COM_ERROR;
  else if (bytesRead <= 0)
    return GETCHAR_NO_DATA_RECEIVED;

  return (int16_t)receiveDataBuffer[0] & 0xFF;
}

bool commSendChar(HANDLE hComm, char character) {
  DWORD bytesWritten = 0;

  if (!WriteFile(hComm, &character, sizeof(character), &bytesWritten, NULL)) {
    DWORD win32ErrorCode = GetLastError();
    fprintf(stderr,
            "(0-0:0-0) %s[Error]: Error in Writing Byte to Serial Port "
            "(Windows error %lu).%s\n",
            COL_RED, win32ErrorCode, AC_NORMAL);
    exit(WRITEFILE_ERROR);
  }

  if (bytesWritten != sizeof(character)) {
    fprintf(stderr,
            "(0-0:0-0) %s[Error]: Incomplete write to Serial Port "
            "(wrote %lu of %zu bytes).%s\n",
            COL_RED, bytesWritten, sizeof(character), AC_NORMAL);
    exit(WRITEFILE_ERROR);
  }

  FlushFileBuffers(hComm);
  return true;
}

int sendCommPacket(HANDLE hComm, volatile CommPacket *packet) {
  uint8_t *charArr = malloc(packet->argCount + PACKET_NON_ARG_BYTES);
  uint16_t checkSum = 0;

  // Set Header
  charArr[0] = packet->packetHeader;
  checkSum += charArr[0];
  // Set ID
  charArr[1] = (uint8_t)(packet->id >> 24) & 0xFF;
  charArr[2] = (uint8_t)(packet->id >> 16) & 0xFF;
  charArr[3] = (uint8_t)(packet->id >> 8) & 0xFF;
  charArr[4] = (uint8_t)(packet->id) & 0xFF;
  checkSum += charArr[1];
  checkSum += charArr[2];
  checkSum += charArr[3];
  checkSum += charArr[4];
  // Set Arglen
  charArr[5] = packet->argCount;
  checkSum += charArr[5];
  // Set Args
  uint8_t *argPtr = &charArr[6];
  for (int i = 0; i < packet->argCount; i++) {
    uint8_t arg = packet->args[i];
    argPtr[i] = arg;
    checkSum += arg;
  }
  // Set Checksum
  charArr[packet->argCount + PACKET_NON_ARG_BYTES - 2] =
      (uint8_t)(checkSum >> 8);
  charArr[packet->argCount + PACKET_NON_ARG_BYTES - 1] = (uint8_t)checkSum;

#ifdef STATUS_PRINTING
  printf("Uploading: {\n");
  for (int i = 0; i < packet->argCount + PACKET_NON_ARG_BYTES; i++) {
    printf("%X, ", charArr[i]);
  }
  printf("\n}\n");
#endif

  // upload
  DWORD bytesWritten = 0;

  if (!WriteFile(hComm, charArr, packet->argCount + PACKET_NON_ARG_BYTES,
                 &bytesWritten, NULL)) {
    DWORD win32ErrorCode = GetLastError();
    fprintf(stderr,
            "(0-0:0-0) %s[Error]: Error in Writing Bytes to Serial Port "
            "(Windows error %lu).\n%s",
            COL_RED, win32ErrorCode, AC_NORMAL);
    free(charArr);
    exit(WRITEFILE_ERROR);
  }

  if (bytesWritten != packet->argCount + PACKET_NON_ARG_BYTES) {
    fprintf(stderr,
            "(0-0:0-0) %s[Error]: Incomplete write to Serial Port "
            "(wrote %lu of %u bytes).\n%s",
            COL_RED, bytesWritten,
            (unsigned int)(packet->argCount + PACKET_NON_ARG_BYTES),
            AC_NORMAL);
    free(charArr);
    exit(WRITEFILE_ERROR);
  }

  FlushFileBuffers(hComm);
  free(charArr);
  return checkSum;
}

static bool checkPassword() {
  uint64_t startTime = unix_time_ms_windows();

  for (int i = 0; i < sizeof(ARDUINO_STARTUP_PW) - 1; i++) {
    char c;

    while (true) {
      uint16_t received = commGetChar(commHandle);
      if (received == GETCHAR_NO_DATA_RECEIVED) {
        // Prevent unlimited timeout
        if (unix_time_ms_windows() - startTime > MAX_PW_DELAY) {
          return false;
        }
        continue;
      } else if (received == GETCHAR_COM_ERROR) {
        defaultError("Error whilst trying to read serial input.");
        exit(READFILE_ERROR);
      } else {
        c = (uint8_t)received;
        break;
      }
    }

    if (c == *(ARDUINO_STARTUP_PW + i)) continue; // Correct char
    else                                          // PW is incorrecty
      return false;
  }
  return true;
}

static void initializeSerial(bool silent);

static bool hasQueuedCommands(void) {
  pthread_mutex_lock(&commBuffMutex);
  bool hasCommands = commBuff.count > 0;
  pthread_mutex_unlock(&commBuffMutex);
  return hasCommands;
}

static void tryUploadingVM() {
  // Ask to upload my VM to Arduino
  printf("%sConnected Arduino is not running Arduint VM.\nShould Arduint "
         "VM be uploaded to Arduino?\n %s! Warning ! This will overwrite "
         "the current saved program on the Arduino!%s [y/n]\n",
         COL_YELLOW, COL_RED, AC_NORMAL);
  fflush(stdout);
  char response = 'n';

GET_RESPONSE:
  scanf(" %c", &response);
  if (response == 'n' || response == 'N') exit(0);
  else if (response != 'y' && response != 'Y') {
    printf("Unexpected response. Please enter either 'y' or 'n' "
           "(yes/no).\n");
    fflush(stdout);
    goto GET_RESPONSE;
  }

  // Upload VM with an AVRdude subprocess
  // First close our serial handle
  CloseHandle(commHandle);
  printf("\nArduint VM is getting flashed to Arduino...");
  if (uploadVm(cmdFlags.comPort)) {
    printf("\r%sArduint VM has been succesfully flashed to Arduino!\n%sArduino "
           "will now be reconnected...%s\n",
           COL_GREEN, COL_YELLOW, AC_NORMAL);
  } else {
    printf("\r%sFailed to upload VM to Arduino. Exiting process.       %s",
           COL_RED, AC_NORMAL);
    exit(-1);
  }
  fflush(stdout);
  initializeSerial(true);
}

static void initializeSerial(bool silent) {
  commHandle = openHandle(cmdFlags.comPort);

  int result = configureDCB(commHandle);
  switch (result) {
  case 0: break;
  case GETCOMMSTATE_ERROR:
    defaultError("Error getting state of COM port.");
    exit(result);
  case SETCOMMSTATE_ERROR:
    defaultError("Error setting state of COM port.");
    exit(result);
  case PURGECOMMBUF_ERROR:
    defaultError("Error cleaning up COM port buffer.");
    exit(result);
  case SETTIMEOUT_ERROR:
    defaultError("Error setting timeouts of COM port.");
    exit(result);
  }

  printf("\n%sSerial initialized on PC. Waiting for Arduino reboot...%s\n",
         COL_YELLOW, AC_NORMAL);
  fflush(stdout);
  Sleep(2000); // Wait 2 seconds for Arduino bootloader

  // Wait until 0xAA is received
  uint64_t startTime = unix_time_ms_windows();
  while (keepRunning) {
    int16_t input = commGetChar(commHandle);

    if (input == GETCHAR_COM_ERROR) {
      defaultError("Error whilst trying to read serial input.");
      exit(READFILE_ERROR);
    } else if (input == GETCHAR_NO_DATA_RECEIVED &&
               unix_time_ms_windows() - startTime < MAX_PW_DELAY) {
      continue; // check for timeout, then flash
    } else if (input == 0xAA && checkPassword())
      break;

    // The Arduino probably does not have our VM installed.
    if (input != GETCHAR_NO_DATA_RECEIVED)
      defaultError("(0-0:0-0) %s[Warning]: Received unexpected byte during "
                   "Arduino startup sequence: '%d'%s\n",
                   COL_YELLOW, input, AC_NORMAL);
    tryUploadingVM();
    break;
  }

  if (!silent)
    printf("%sConnected to Arduino! Ready to execute program.%s\n\n", COL_GREEN,
           AC_NORMAL);
  fflush(stdout);
}

BOOL WINAPI CtrlHandler(DWORD fdwCtrlType) {
  if (fdwCtrlType == CTRL_C_EVENT) {
    keepRunning = false;
    printf("\n[Ctrl+C] Exiting...\n");

    if (commHandle != INVALID_HANDLE_VALUE) {
      // 1. Abort any ongoing read/write operations immediately
      PurgeComm(commHandle,
                PURGE_TXABORT | PURGE_RXABORT | PURGE_TXCLEAR | PURGE_RXCLEAR);
      // 2. Safely close the Windows kernel handle
      CloseHandle(commHandle);
      printf("\nCOM port closed cleanly.\n");
    }

    if (commHandler.isRunning) {
      pthread_cancel(commHandler.thread);
      pthread_join(commHandler.thread, NULL);
      printf("\nCOM process has exited.\n");
    }

    ExitProcess(0);
  }
  return TRUE;
}

void pushSerialCommand(uint8_t op) {
  while (true) {
    pthread_mutex_lock(&commBuffMutex);
    bool success = ringBuffPush(&commBuff, &op);
    pthread_mutex_unlock(&commBuffMutex);
    if (success) return;
    Sleep(1);
  }
}

void pushSerialCommands(int amount, const uint8_t *opList) {
  if (amount <= 0) return;
  if (amount > COMM_BUFFER_SIZE) return;
  if (opList == NULL) return;

  while (true) {
    pthread_mutex_lock(&commBuffMutex);
    bool success = ringBuffPushArr(&commBuff, amount, opList);
    pthread_mutex_unlock(&commBuffMutex);
    if (success) return;
    Sleep(1);
  }
}

void *bufferSerialPort(void *arg) {
  // Check if any serial commands have been pushed
  uint64_t lastPush = unix_time_ms_windows();

  Vector arduinoPacketSizes = initVector(sizeof(int));
  int arduinoBuff = 0;

  while (keepRunning || hasQueuedCommands() || arduinoBuff > 0) {
    // Firstly, check if the Arduino has sent an instruction complete cmd
    uint16_t ardChar = commGetChar(commHandle);
    if (ardChar == GETCHAR_COM_ERROR) {
      defaultError("Error while reading byte from serial port.");
      return NULL;
    }
    if (ardChar != GETCHAR_NO_DATA_RECEIVED) {
      switch (ardChar) {
      case ARDUINO_PACKET_EXECUTED: {
        // Pop the backup info
        int packetSize;
        vecPop(&arduinoPacketSizes, &packetSize);
        arduinoBuff -= packetSize;
        break;
      }
      case ARDUINO_PACKET_CORRUPTED: {
        // Report error
        defaultError("Arduino received corrupted data. Execution might be "
                     "unexpectedly hindered.");
        break;
      }
      }
    }

    pthread_mutex_lock(&commBuffMutex);
    // If the capacity is over halfway, OR the minimum time has elapsed, send
    // a COMMpacket
    if ((arduinoBuff + commBuff.count + PACKET_NON_ARG_BYTES <=
         ARDUINO_BUFFER_SIZE) &&
        ((unix_time_ms_windows() >= lastPush + COMM_BUFFER_MAX_TIME &&
          commBuff.count > 0) ||
         commBuff.count >= COMM_BUFFER_SIZE / 2)) {
      CommPacket packet;
      packet.packetHeader = PACKET_HEAD_ASYNC;
      packet.id = packetIdCounter++;
      packet.argCount = commBuff.count;

      uint8_t argArr[commBuff.count];

      ringBuffPopArr(&commBuff, commBuff.count, argArr);

      packet.args = argArr;

      // send it!
      int checkSum;
      while (checkSum = sendCommPacket(commHandle, &packet) == false);
      lastPush = unix_time_ms_windows();

      // And finally backup arduino buffer
      // Backup starting point & size
      int packetSize = packet.argCount + PACKET_NON_ARG_BYTES;
      vecPush(&arduinoPacketSizes, &packetSize);
      arduinoBuff += packetSize;
    }
    pthread_mutex_unlock(&commBuffMutex);
    Sleep(1);
  }
  return NULL;
}

bool startupCommController(char *port) {
  if (commHandle != INVALID_HANDLE_VALUE) return false;

  initializeSerial(false);
  commBuff = makeRingBuffer(sizeof(uint8_t), COMM_BUFFER_SIZE);

  pthread_create(&commHandler.thread, NULL, bufferSerialPort, NULL);
  commHandler.isRunning = true;

  SetConsoleCtrlHandler(CtrlHandler, TRUE);
  return true;
}

void exitCommController() {
  keepRunning = false;
  if (commHandler.isRunning) {
    pthread_join(commHandler.thread, NULL);
    commHandler.isRunning = false;
  }
  CloseHandle(commHandle);
  commHandle = INVALID_HANDLE_VALUE;
  printf("\nCOM process has exited.\n");
}

#endif