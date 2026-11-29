// One statement per form of the shipped AArch64 instruction table
// that GNU as takes and llvm-mc rejects, each selecting that form;
// the comment names the entry.
	prfm plil3strm, [x4, #-1] // prfm/unscaled

	// System instructions, named hints, authentication and CASP.
	tlbi vmallws2e1 // tlbi/vmallws2e1
	tlbi vmallws2e1nxs // tlbi/vmallws2e1nxs
	bti r // bti/r
	clearbhb // clearbhb
	stshh keep // stshh/keep
	stshh strm // stshh/strm
	shuh ph // shuh/ph
	shuh // shuh
	stcph // stcph
