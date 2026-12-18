package org.aseprite.android;

import android.graphics.Canvas;
import android.graphics.Paint;

/**
 * Hand-crafted 11x11 pixel-art icons rendered with crisp nearest-neighbor
 * rectangles so the Android Tablet Rail visually matches Aseprite's own
 * pixel-art toolbar icons in both Light Mode and Dark Mode.
 */
public final class AsepritePixelIcons {

    private AsepritePixelIcons() {}

    public static final String[] ICON_UNDO = {
            "...........",
            "....#......",
            "...##......",
            "..########.",
            "...##....#.",
            "....#....#.",
            ".........#.",
            "........##.",
            "...######..",
            "...........",
            "...........",
    };

    public static final String[] ICON_REDO = {
            "...........",
            "......#....",
            "......##...",
            ".########..",
            ".#....##...",
            ".#....#....",
            ".#.........",
            ".##........",
            "..######...",
            "...........",
            "...........",
    };

    public static final String[] ICON_SHIFT = {
            ".....#.....",
            "....#.#....",
            "...#...#...",
            "..#.....#..",
            ".#.......#.",
            ".###...###.",
            "...#...#...",
            "...#...#...",
            "...#...#...",
            "...#####...",
            "...........",
    };

    public static final String[] ICON_EYEDROPPER = {
            "........##.",
            ".......###.",
            "......###..",
            ".....###...",
            "....###....",
            "...#.#.....",
            "..#.#......",
            ".#.#.......",
            ".##........",
            "#..........",
            "...........",
    };

    public static final String[] ICON_HAND = {
            ".....#.....",
            "....###....",
            "...#.#.#...",
            ".....#.....",
            "..#..#..#..",
            ".#########.",
            "..#..#..#..",
            ".....#.....",
            "...#.#.#...",
            "....###....",
            ".....#.....",
    };

    public static final String[] ICON_PEN = {
            "........##.",
            ".......###.",
            "......##.#.",
            ".....##.#..",
            "....##.#...",
            "...##.#....",
            "..##.#.....",
            "..###......",
            ".##........",
            ".#.........",
            "...........",
    };

    public static final String[] ICON_TIMELINE = {
            "...........",
            ".#########.",
            ".#.#.#.#.#.",
            ".#########.",
            ".#.......#.",
            ".#..###..#.",
            ".#..###..#.",
            ".#.......#.",
            ".#########.",
            "...........",
            "...........",
    };

    public static final String[] ICON_KEYBOARD = {
            "...........",
            ".#########.",
            ".#.......#.",
            ".#.#.#.#.#.",
            ".#.......#.",
            ".#.#.#.#.#.",
            ".#.......#.",
            ".#.#####.#.",
            ".#########.",
            "...........",
            "...........",
    };

    public static final String[] ICON_MORE = {
            "...........",
            "...........",
            "...........",
            "...........",
            ".##..##.##.",
            ".##..##.##.",
            "...........",
            "...........",
            "...........",
            "...........",
            "...........",
    };

    public static final String[] ICON_RAIL = {
            "...........",
            ".#########.",
            ".##.#....#.",
            ".##.#....#.",
            ".##.#....#.",
            ".##.#....#.",
            ".##.#....#.",
            ".##.#....#.",
            ".#########.",
            "...........",
            "...........",
    };

    public static final String[] ICON_CTRL = {
            "...........",
            "...........",
            "...#####...",
            "..##...##..",
            ".##........",
            ".##........",
            ".##........",
            "..##...##..",
            "...#####...",
            "...........",
            "...........",
    };

    public static final String[] ICON_BRUSH_PLUS = {
            "...........",
            ".....#.....",
            ".....#.....",
            ".....#.....",
            ".....#.....",
            ".#########.",
            ".....#.....",
            ".....#.....",
            ".....#.....",
            ".....#.....",
            "...........",
    };

    public static final String[] ICON_BRUSH_MINUS = {
            "...........",
            "...........",
            "...........",
            "...........",
            "...........",
            ".#########.",
            "...........",
            "...........",
            "...........",
            "...........",
            "...........",
    };

    public static final String[] ICON_FLIP_H = {
            ".....#.....",
            "....#.#....",
            "...#...#...",
            "..#..#..#..",
            ".#...#...#.",
            "##...#...##",
            ".#...#...#.",
            "..#..#..#..",
            "...#...#...",
            "....#.#....",
            ".....#.....",
    };

    public static final String[] ICON_DESELECT = {
            "...........",
            ".##.#.#.##.",
            ".#.......#.",
            "...........",
            ".#..#.#..#.",
            ".....#.....",
            ".#..#.#..#.",
            "...........",
            ".#.......#.",
            ".##.#.#.##.",
            "...........",
    };

    public static final String[] ICON_GRID = {
            "...........",
            "...#...#...",
            "...#...#...",
            ".#########.",
            "...#...#...",
            "...#...#...",
            "...#...#...",
            ".#########.",
            "...#...#...",
            "...#...#...",
            "...........",
    };

    public static final String[] ICON_MOD_MENU = {
            "....###....",
            "..#.###.#..",
            ".#########.",
            ".###...###.",
            "###.....###",
            "###..#..###",
            "###.....###",
            ".###...###.",
            ".#########.",
            "..#.###.#..",
            "....###....",
    };

    public static final String[] ICON_PC_MODE = {
            "...........",
            ".#########.",
            ".#.......#.",
            ".#.......#.",
            ".#.......#.",
            ".#.......#.",
            ".#########.",
            "....###....",
            "....###....",
            "..#######..",
            "...........",
    };

    /**
     * Draws an 11x11 pixel-art icon centered inside the given bounds at an
     * integer pixel scale so every pixel stays razor sharp.
     */
    public static void drawIcon(
            Canvas canvas,
            Paint paint,
            String[] grid,
            int centerX,
            int centerY,
            int scalePx,
            int color) {
        if (grid == null || grid.length == 0) {
            return;
        }
        int rows = grid.length;
        int cols = grid[0].length();
        int totalW = cols * scalePx;
        int totalH = rows * scalePx;
        int startX = centerX - totalW / 2;
        int startY = centerY - totalH / 2;

        paint.setAntiAlias(false);
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(color);
        for (int r = 0; r < rows; r++) {
            String row = grid[r];
            for (int c = 0; c < cols; c++) {
                if (row.charAt(c) == '#') {
                    int x = startX + c * scalePx;
                    int y = startY + r * scalePx;
                    canvas.drawRect(x, y, x + scalePx, y + scalePx, paint);
                }
            }
        }
    }
}
