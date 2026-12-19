# Mô hình SystemC/TLM – dùng CHUNG src/detector.c + src/config.c với chương trình dashcam
#   make run    : kịch bản tổng hợp (models/data/imu_synthetic.csv)
#   make real   : dữ liệu IMU thật ghi trên Pi (models/data/imu_real_labeled.csv)
SYSTEMC_HOME ?= /usr/local/systemc-3.0.2
ROOT      = ../..
INC       = -I$(ROOT)/src -I$(ROOT)/third_party/inih
CFLAGS    = -std=c11 -O2 -Wall -ffp-contract=off $(INC) -DINI_MAX_LINE=512
CXXFLAGS  = -std=c++17 -O2 -Wall -ffp-contract=off -I$(SYSTEMC_HOME)/include $(INC)
LDFLAGS   = -L$(SYSTEMC_HOME)/lib -Wl,-rpath,$(SYSTEMC_HOME)/lib -lsystemc -lm
C_OBJ     = detector.o config.o ini.o

dashcam_model: dashcam_model.cpp $(C_OBJ)
	g++ $(CXXFLAGS) dashcam_model.cpp $(C_OBJ) -o $@ $(LDFLAGS)

detector.o: $(ROOT)/src/detector.c $(ROOT)/src/detector.h
	gcc $(CFLAGS) -c $< -o $@
config.o: $(ROOT)/src/config.c $(ROOT)/src/config.h
	gcc $(CFLAGS) -c $< -o $@
ini.o: $(ROOT)/third_party/inih/ini.c
	gcc $(CFLAGS) -c $< -o $@

run: dashcam_model
	./dashcam_model | tee run_output.txt

real: dashcam_model
	./dashcam_model --csv ../data/imu_real_labeled.csv | tee run_output_real.txt

clean:
	$(RM) dashcam_model $(C_OBJ) detector_trace.csv dashcam_trace.vcd systemc_events.txt run_output*.txt

.PHONY: run real clean
