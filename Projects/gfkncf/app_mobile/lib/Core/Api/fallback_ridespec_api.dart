import 'package:app_mobile/Core/Api/app_models.dart';
import 'package:app_mobile/Core/Api/ridespec_api_interface.dart';

class FallbackRideSpecApi implements RideSpecApiInterface {
  FallbackRideSpecApi({
    required RideSpecApiInterface primary,
    required RideSpecApiInterface fallback,
  }) : _primary = primary,
       _fallback = fallback;

  final RideSpecApiInterface _primary;
  final RideSpecApiInterface _fallback;

  @override
  Future<HomeFeed> fetchHomeFeed() async {
    try {
      return await _primary.fetchHomeFeed();
    } catch (_) {
      return _fallback.fetchHomeFeed();
    }
  }

  @override
  Future<ConfiguratorBootstrap> fetchConfigurator() async {
    try {
      return await _primary.fetchConfigurator();
    } catch (_) {
      return _fallback.fetchConfigurator();
    }
  }

  @override
  Future<List<GarageBuild>> fetchGarageBuilds() async {
    try {
      return await _primary.fetchGarageBuilds();
    } catch (_) {
      return _fallback.fetchGarageBuilds();
    }
  }

  @override
  Future<List<OrderSummary>> fetchOrders() async {
    try {
      return await _primary.fetchOrders();
    } catch (_) {
      return _fallback.fetchOrders();
    }
  }

  @override
  Future<ProfileSnapshot> fetchProfile() async {
    try {
      return await _primary.fetchProfile();
    } catch (_) {
      return _fallback.fetchProfile();
    }
  }
}
