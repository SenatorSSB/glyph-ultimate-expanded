const std = @import("std");

//could make this comptime based on build args
pub const FS_START = 0x1017f000;
pub const FS_END   = 0x101ff000;

pub const Uf2Block = struct {
    magicStart0: u32,
    magicStart1: u32,
    flags: u32,
    targetAddr: u32,
    payloadSize: u32,
    blockNo: u32,
    numBlocks: u32,
    fileSize: u32, //aka familyid
    data: [476]u8,
    magicEnd: u32,

    const Self = @This();

    pub fn print(self: Self, file: std.fs.File, num_blocks: u32) !void {
        try file.writeAll(std.mem.asBytes(&self.magicStart0));
        try file.writeAll(std.mem.asBytes(&self.magicStart1));
        try file.writeAll(std.mem.asBytes(&self.flags));
        try file.writeAll(std.mem.asBytes(&self.targetAddr));
        try file.writeAll(std.mem.asBytes(&self.payloadSize));
        try file.writeAll(std.mem.asBytes(&self.blockNo));
        try file.writeAll(std.mem.asBytes(&num_blocks));
        try file.writeAll(std.mem.asBytes(&self.fileSize));
        try file.writeAll(&self.data);
        try file.writeAll(std.mem.asBytes(&self.magicEnd));
    }

    pub fn blank(target_addr: u32, block_num: u32, flags: u32, family: u32) Self {
        return Self {
            .magicStart0 = 0x0A324655,
            .magicStart1 = 0x9E5D5157,
            .flags = flags,
            .targetAddr = target_addr,
            .payloadSize = 256,
            .blockNo = block_num,
            .numBlocks = 0,
            .fileSize = family,
            .data = std.mem.zeroes([476]u8),
            .magicEnd = 0x0AB16F30,
        };
    }

    pub fn fromBuffer(input: []const u8) !Self {
        const input_len = input.len;
        if(input_len != 512) { 
            std.debug.print("expected len of 512, got {}\n", .{ input_len });
            return error.BadLength;
        }

        var out_block = std.mem.zeroes(Uf2Block);

        @memcpy(std.mem.asBytes(&out_block.magicStart0), input[0..4]);
        @memcpy(std.mem.asBytes(&out_block.magicStart1), input[4..8]);
        @memcpy(std.mem.asBytes(&out_block.flags), input[8..12]);
        @memcpy(std.mem.asBytes(&out_block.targetAddr), input[12..16]);
        @memcpy(std.mem.asBytes(&out_block.payloadSize), input[16..20]);
        @memcpy(std.mem.asBytes(&out_block.blockNo), input[20..24]);
        @memcpy(std.mem.asBytes(&out_block.numBlocks), input[24..28]);
        @memcpy(std.mem.asBytes(&out_block.fileSize), input[28..32]);
        @memcpy(std.mem.asBytes(&out_block.data), input[32..508]);
        @memcpy(std.mem.asBytes(&out_block.magicEnd), input[508..512]);

        if(out_block.magicStart0 != 0x0A324655) {
            std.debug.print("magicStart0: {x}\n", .{out_block.magicStart0});
            return error.BadMagic0;
        }
        if(out_block.magicStart1 != 0x9E5D5157) {
            std.debug.print("magicStart1: {x}\n", .{out_block.magicStart1});
            return error.BadMagic1;
        }
        if(out_block.flags != 0x00002000) {
            std.debug.print("flags: {x}\n", .{out_block.flags});
            return error.UnsupportedFlags;
        }

        if(out_block.magicEnd != 0x0AB16F30) {
            std.debug.print("magicEnd: {x}\n", .{out_block.magicEnd});
            return error.BadMagicEnd;
        }

        const block_start = out_block.targetAddr;
        const block_end = block_start + out_block.numBlocks;

        //valid because fs should be >476 bytes
        if((block_start > FS_START and block_start < FS_END) or 
            (block_end > FS_START and block_end < FS_END)) {
            return error.FSOverlap;
        }

        return out_block;
    }
};

pub const Uf2Iterator = struct {
    buf: []const u8,
    pos: usize,

    const Self = @This();

    pub fn init(input: []const u8) !Self {
        if(input.len % 512 != 0) {
            std.debug.print("uf2 len: {}\n", .{input.len});
            return error.BadUf2Length;
        }

        return Self {
            .buf = input,
            .pos = 0,
        };
    }

    pub fn next(self: *Self) !?Uf2Block {
        if(self.pos >= self.buf.len) return null;

        const block = Uf2Block.fromBuffer(self.buf[self.pos..(self.pos + 512)]) catch |err| {
            std.debug.print("error on block {}: {}\n", .{(self.pos + 512) / 512, err});
            return err;
        };
        self.pos += 512;
        return block;
    }
};
