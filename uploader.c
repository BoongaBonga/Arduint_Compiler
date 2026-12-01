#ifndef ARDUINT_UPLOAD_C
#define ARDUINT_UPLOAD_C

#include <stdbool.h>
#include <stdio.h>
#include <windows.h>

static bool extract_resource(int res_id, const char *out_path) {
  HRSRC res = FindResourceA(NULL, MAKEINTRESOURCEA(res_id), RT_RCDATA);
  if (!res) return false;

  DWORD size = SizeofResource(NULL, res);
  HGLOBAL loaded = LoadResource(NULL, res);
  if (!loaded) return false;

  void *data = LockResource(loaded);
  if (!data) return false;

  // Skip writing if the file is already extracted with the exact same size
  WIN32_FILE_ATTRIBUTE_DATA attr;
  if (GetFileAttributesExA(out_path, GetFileExInfoStandard, &attr) &&
      attr.nFileSizeLow == size) {
    return true;
  }

  FILE *f = fopen(out_path, "wb");
  if (!f) return false;
  bool ok = (fwrite(data, 1, size, f) == size);
  fclose(f);
  return ok;
}

bool uploadVm(const char *com_port) {
  char temp_dir[MAX_PATH];
  if (GetTempPathA(MAX_PATH, temp_dir) == 0) return false;

  char work_dir[MAX_PATH], exe_path[MAX_PATH], conf_path[MAX_PATH],
      hex_path[MAX_PATH];
  snprintf(work_dir, sizeof(work_dir), "%smy_lang_vm", temp_dir);
  CreateDirectoryA(work_dir, NULL);

  snprintf(exe_path, sizeof(exe_path), "%s\\avrdude.exe", work_dir);
  snprintf(conf_path, sizeof(conf_path), "%s\\avrdude.conf", work_dir);
  snprintf(hex_path, sizeof(hex_path), "%s\\main.hex", work_dir);

  if (!extract_resource(101, exe_path)) return false;
  if (!extract_resource(102, conf_path)) return false;
  if (!extract_resource(103, hex_path)) return false;

  // Exact command from your Makefile, plus -C for the extracted avrdude.conf
  char cmd_line[1024];
  snprintf(cmd_line, sizeof(cmd_line),
           "\"%s\" -C \"%s\" -D -p atmega328p -c arduino -P %s -b 115200 -U "
           "flash:w:\"%s\":i",
           exe_path, conf_path, com_port, hex_path);

  STARTUPINFOA si = {0};
  PROCESS_INFORMATION pi = {0};
  si.cb = sizeof(si);

  // CREATE_NO_WINDOW hides the console popup
  if (!CreateProcessA(NULL, cmd_line, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL,
                      NULL, &si, &pi)) {
    return false;
  }

  WaitForSingleObject(pi.hProcess, INFINITE);

  DWORD exit_code = 1;
  GetExitCodeProcess(pi.hProcess, &exit_code);
  CloseHandle(pi.hProcess);
  CloseHandle(pi.hThread);

  return (exit_code == 0);
}

#endif