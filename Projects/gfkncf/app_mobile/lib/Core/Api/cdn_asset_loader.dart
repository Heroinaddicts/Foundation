class CdnAssetLoader {
  CdnAssetLoader({required this.baseUrl});

  final String baseUrl;

  Uri resolveAsset(String assetKey) {
    return Uri.parse('$baseUrl/$assetKey');
  }

  Future<List<Uri>> preloadAssets(Iterable<String> assetKeys) async {
    await Future<void>.delayed(const Duration(milliseconds: 120));
    return assetKeys.map(resolveAsset).toList();
  }
}
