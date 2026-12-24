MODULE_NAME = iso9660
C_CODE = main.c names.c files.c
ASM_CODE =
CLEAN =
ALL_TARGETS =

LDOPTS = $(STAGING)/lib/libfsdriver.a $(STAGING)/lib/libdevmgr.a
ALL_OBJS = $(STAGING)/lib/libfsdriver.a $(STAGING)/lib/libdevmgr.a

include $(BUILD_HELPERS)/Makefile.user
