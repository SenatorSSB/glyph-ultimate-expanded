const std = @import("std");
const glyph_nuker = @import("glyph_nuker");

const num_fs_blocks = (glyph_nuker.FS_END - glyph_nuker.FS_START) / 256;

pub fn main() !void {
    const allocator = std.heap.page_allocator;
    const args = try std.process.argsAlloc(allocator);
    switch (args.len) {
        0, 1 => return error.NoArguments,
        2 => {},
        else => return error.TooManyArguments,
    }

    const cwd = std.fs.cwd();
    const uf2_file = try cwd.openFile(args[1], .{.mode = .read_only});
    defer uf2_file.close();
    const uf2_data = try uf2_file.readToEndAlloc(allocator, 2_000_000);

    var block_list: std.array_list.Aligned(glyph_nuker.Uf2Block, null) = .empty;

    var uf2_iter = try glyph_nuker.Uf2Iterator.init(uf2_data);
    var last_block_number: u32 = 0;
    var family_name: u32 = 0;
    var flags: u32 = 0;

    while(try uf2_iter.next()) |block| {
        try block_list.append(allocator, block);
        last_block_number = block.blockNo;
        family_name = block.fileSize;
        flags = block.flags;
    }

    var i: u32 = 0;
    while(i < num_fs_blocks): (i += 1) {
        const addr = glyph_nuker.FS_START + (i * 256);
        const new_blank = glyph_nuker.Uf2Block.blank(addr, i + last_block_number + 1, flags, family_name);
        try block_list.append(allocator, new_blank);
    }

    const out = try block_list.toOwnedSlice(allocator);
    const num_blocks: u32 = @intCast(out.len);
    const out_name = try std.mem.concat(allocator, u8, &[_][]const u8{ std.fs.path.stem(args[1]), "_with_config_reset.uf2" });
    const out_file = try cwd.createFile(out_name, .{});
    defer out_file.close();

    var prev_blockno: u32 = 0;
    for(out) |block| {
        if(prev_blockno != 0) {
            if(prev_blockno + 1 != block.blockNo) {
                std.debug.print("uh oh at block {} - {}\n", .{prev_blockno, block.blockNo});
                return error.BadBlockNumbering;
            }
        }
        // std.debug.print("{}\n", .{block.blockNo});
        try block.print(out_file, num_blocks);
        prev_blockno = block.blockNo;
    }

    // std.debug.print("{}\n", .{prev_blockno});
    // std.debug.print("{}\n", .{num_blocks});
}
