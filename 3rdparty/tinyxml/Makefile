TOPDIR = ../
include $(TOPDIR)/common.mk

CUR_PATH = ./
OBJ_PATH = 

ALL_CPP =    $(foreach dir,$(CUR_PATH),$(wildcard $(dir)*.cpp))
ALL_CPPOBJ = $(patsubst $(CUR_PATH)%.cpp,%.o,$(ALL_CPP))

ALL_C  =     $(foreach dir,$(CUR_PATH),$(wildcard $(dir)*.c))
ALL_COBJ =   $(patsubst $(CUR_PATH)%.c,%.o,$(ALL_C))
ALL_OBJ =    $(ALL_CPPOBJ) $(ALL_COBJ)




all: $(ALL_OBJ)
	@echo $(ALL_OBJ)
.c.o:
	cc $(MACRO)  $(INC)  -c  $*.c
	cp $*.o $(OBJDIR)
	
.cpp.o:
	$(CC) $(MACRO) $(CC_FLAG) $(INC) -c $*.cpp 
	cp $*.o $(OBJDIR)


clean:
	rm *.o
