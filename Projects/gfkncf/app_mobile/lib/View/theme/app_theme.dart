import 'package:flutter/material.dart';

class AppTheme {
  static const Color ink = Color(0xFF111827);
  static const Color sand = Color(0xFFF7F3EC);
  static const Color paper = Color(0xFFFFFBF5);
  static const Color accent = Color(0xFFF97316);
  static const Color cobalt = Color(0xFF2563EB);
  static const Color pine = Color(0xFF1F5E56);

  static ThemeData build() {
    final baseScheme = ColorScheme.fromSeed(
      seedColor: accent,
      brightness: Brightness.light,
    );

    final textTheme = Typography.material2021().black.copyWith(
      displayLarge: const TextStyle(
        fontSize: 42,
        fontWeight: FontWeight.w800,
        height: 1.02,
        letterSpacing: -1.4,
        color: ink,
      ),
      displayMedium: const TextStyle(
        fontSize: 30,
        fontWeight: FontWeight.w800,
        height: 1.08,
        letterSpacing: -0.8,
        color: ink,
      ),
      headlineMedium: const TextStyle(
        fontSize: 22,
        fontWeight: FontWeight.w700,
        height: 1.15,
        letterSpacing: -0.4,
        color: ink,
      ),
      titleLarge: const TextStyle(
        fontSize: 18,
        fontWeight: FontWeight.w700,
        color: ink,
      ),
      bodyLarge: const TextStyle(fontSize: 16, height: 1.45, color: ink),
      bodyMedium: TextStyle(
        fontSize: 14,
        height: 1.45,
        color: ink.withValues(alpha: 0.74),
      ),
      labelLarge: const TextStyle(fontSize: 14, fontWeight: FontWeight.w700),
    );

    return ThemeData(
      useMaterial3: true,
      colorScheme: baseScheme.copyWith(
        primary: accent,
        secondary: cobalt,
        tertiary: pine,
        surface: paper,
        onSurface: ink,
        outline: const Color(0xFFD7D2C7),
      ),
      scaffoldBackgroundColor: sand,
      textTheme: textTheme,
      cardTheme: CardThemeData(
        margin: EdgeInsets.zero,
        elevation: 0,
        color: paper,
        shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(28)),
      ),
      chipTheme: ChipThemeData(
        backgroundColor: Colors.white,
        selectedColor: accent.withValues(alpha: 0.15),
        side: BorderSide(color: Colors.black.withValues(alpha: 0.08)),
        shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(100)),
        padding: const EdgeInsets.symmetric(horizontal: 12, vertical: 8),
        labelStyle: textTheme.bodyMedium?.copyWith(
          color: ink,
          fontWeight: FontWeight.w600,
        ),
      ),
      navigationBarTheme: NavigationBarThemeData(
        backgroundColor: Colors.white.withValues(alpha: 0.92),
        indicatorColor: accent.withValues(alpha: 0.12),
        labelTextStyle: WidgetStateProperty.resolveWith((states) {
          return TextStyle(
            fontSize: 12,
            fontWeight: states.contains(WidgetState.selected)
                ? FontWeight.w700
                : FontWeight.w500,
            color: ink,
          );
        }),
      ),
      filledButtonTheme: FilledButtonThemeData(
        style: FilledButton.styleFrom(
          backgroundColor: ink,
          foregroundColor: Colors.white,
          minimumSize: const Size(0, 56),
          textStyle: const TextStyle(fontSize: 15, fontWeight: FontWeight.w700),
          shape: RoundedRectangleBorder(
            borderRadius: BorderRadius.circular(20),
          ),
        ),
      ),
      outlinedButtonTheme: OutlinedButtonThemeData(
        style: OutlinedButton.styleFrom(
          foregroundColor: ink,
          minimumSize: const Size(0, 48),
          side: BorderSide(color: ink.withValues(alpha: 0.14)),
          shape: RoundedRectangleBorder(
            borderRadius: BorderRadius.circular(18),
          ),
        ),
      ),
      dividerColor: Colors.black.withValues(alpha: 0.08),
    );
  }
}
