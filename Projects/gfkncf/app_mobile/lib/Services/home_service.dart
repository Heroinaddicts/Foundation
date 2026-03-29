import 'package:app_mobile/Core/Api/cdn_asset_loader.dart';
import 'package:app_mobile/Core/Api/app_models.dart';
import 'package:app_mobile/Core/Api/ridespec_api_interface.dart';
import 'package:app_mobile/Services/Interface/home_service_interface.dart';

class HomeService implements HomeServiceInterface {
  HomeService({
    required RideSpecApiInterface api,
    required CdnAssetLoader assetLoader,
  }) : _api = api,
       _assetLoader = assetLoader;

  final RideSpecApiInterface _api;
  final CdnAssetLoader _assetLoader;

  @override
  Future<HomeFeed> loadHomeFeed() async {
    final feed = await _api.fetchHomeFeed();
    await _assetLoader.preloadAssets(
      feed.featuredBikes.map((bike) => 'bikes/${bike.id}.png'),
    );
    return feed;
  }
}
