// ibex_soc_pkg.sv -- shared constants for the KCU116 Ibex comparison SoC.
//
// The address map deliberately mirrors the HLS softcore's map so the same
// CoreMark image and the same XSCT flow work on both designs:
//
//   0x4000_0000 .. 0x4000_0FFF   control / status registers
//   0x8000_0000 .. 0x8003_FFFF   256 KB on-chip RAM (== RAM_SIZE in core.h)
//
// 0x8000_1000 is the HTIF `tohost` word, exactly as in Benchmarks/coremark.

package ibex_soc_pkg;

  // 65536 words = 256 KB, matching RAM_SIZE in include/core.h.
  parameter int unsigned RamWords     = 65536;
  parameter int unsigned RamAddrWidth = 16;          // $clog2(RamWords)

  parameter logic [31:0] RamBase      = 32'h8000_0000;
  parameter logic [31:0] CtrlBase     = 32'h4000_0000;

  // Ibex fetches its reset vector from {boot_addr_i[31:8], 8'h80} -- there is no
  // way to make it start at 0x8000_0000. Pointing it at a scratch page 128 KB up
  // means the loader can plant a single `j 0x80000000` there and every image
  // boots unmodified, including the prebuilt riscv-tests benchmarks whose
  // register-zeroing prologue runs straight through 0x8000_0080 (landing there
  // would resume mid `lui`/`addi` pair with a garbage t0).
  //
  // 0x8002_0080 is clear of both the program image (<= ~36 KB) and the stack,
  // which aliases to the top of the 256 KB region.
  parameter logic [31:0] BootAddr     = 32'h8002_0000;
  parameter logic [31:0] TrampolineAddr = 32'h8002_0080;

  // HTIF tohost / fromhost. An ODD write to tohost ends the run; an EVEN,
  // non-zero write is a syscall request that must be acknowledged by writing 1
  // to fromhost, or riscv-tests' syscall() spins forever waiting for it. The
  // HLS core does exactly this, so Ibex has to as well or the two are not the
  // same environment.
  parameter logic [31:0] ToHostAddr   = 32'h8000_1000;
  parameter logic [31:0] FromHostAddr = 32'h8000_1040;

  // Control register offsets (byte addresses from CtrlBase).
  parameter int unsigned RegId        = 'h00;  // RO  magic
  parameter int unsigned RegCtrl      = 'h04;  // RW  [0] run, [1] clear (self-clearing)
  parameter int unsigned RegStatus    = 'h08;  // RO  [0] active [1] done [2] sleep
  parameter int unsigned RegToHost    = 'h0C;  // RO  captured tohost low word
  parameter int unsigned RegCyclesLo  = 'h10;  // RO
  parameter int unsigned RegCyclesHi  = 'h14;  // RO
  parameter int unsigned RegLeds      = 'h18;  // RW  [3:0] -> user LEDs
  parameter int unsigned RegMarkA     = 'h20;  // WO  write latches cycles -> MARK_A
  parameter int unsigned RegMarkB     = 'h24;  // WO  write latches cycles -> MARK_B
  parameter int unsigned RegMarkALo   = 'h28;  // RO
  parameter int unsigned RegMarkAHi   = 'h2C;  // RO
  parameter int unsigned RegMarkBLo   = 'h30;  // RO
  parameter int unsigned RegMarkBHi   = 'h34;  // RO

  parameter logic [31:0] SocId        = 32'h1BE0_0116;  // "IBEx / kcu0116"

  // Simple request/response bus. Identical in shape to Ibex's own instruction
  // and data interfaces: `gnt` accepts the request, `rvalid` returns read data
  // exactly one cycle later for every slave in this SoC.
  typedef struct packed {
    logic        req;
    logic        we;
    logic [3:0]  be;
    logic [31:0] addr;
    logic [31:0] wdata;
  } sbus_req_t;

  typedef struct packed {
    logic        gnt;
    logic        rvalid;
    logic [31:0] rdata;
  } sbus_rsp_t;

endpackage
