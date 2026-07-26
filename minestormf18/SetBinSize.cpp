// SetBinSize.cpp : Defines the entry point for the console application.
//

#ifdef _WINDOWS
#include "stdafx.h"
#include <Windows.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

int main(int argc, char* argv[])
{
	if (argc < 2) {
		printf("This tool sets a file to the exact size specified, truncating or padding as needed.\n");
		printf("It can also remove a specified number of bytes from the beginning of the file.\n");
		printf("To remove bytes from the front, use a negative size for number of bytes to remove.\n");
		printf("To set size at end: SetBinSize <filename> <size in bytes>\n");
		return 10;
	}

	FILE *fp = fopen(argv[1], "rb");
	if (NULL == fp) {
		printf("can't open '%s'\n", argv[1]);
		return 20;
	}
	fseek(fp, 0, SEEK_END);
	int now = ftell(fp);
	fclose(fp);

	int want = atoi(argv[2]);
	if (want == 0) {
		printf("Size can't be 0\n");
		return 30;
	}

    // not using the Windows SetFilePointer because we want added bytes to be 0xff
    // (so flash writes are quicker)
    {
		// to remove from the front of the file, we need to rewrite it
		// boo!
		int ms = now;
        if (want > 0) ms = want;
		char *buf = (char*)malloc(ms+1);		// over-allocate
        memset(buf, 0xff, ms+1);
		fp = fopen(argv[1], "rb");
		if (NULL == fp) {
			printf("Error opening file (even though we did mere ms ago...\n");
			return 15;
		}
		int newsize;
		if (want < 0) {
			fseek(fp, -want, SEEK_SET);
			newsize = fread(buf, 1, now+want, fp);
		} else {
			newsize = fread(buf, 1, want, fp);
            if (want > newsize) newsize = want;
		}
		if (newsize == 0) {
			printf("Error reading file!\n");
			return 15;
		}
		fclose(fp);
		fp = fopen(argv[1], "wb");
		if (NULL == fp) {
			printf("Can't write to file! Error %d\n", errno);
			return 15;
		}
		fwrite(buf, 1, newsize, fp);
		fclose(fp);
	}

	return 0;
}

