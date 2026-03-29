import 'package:app_mobile/Core/Api/api_client.dart';
import 'package:app_mobile/Core/Api/app_models.dart';
import 'package:app_mobile/Core/Api/ridespec_api_interface.dart';

class HttpRideSpecApi implements RideSpecApiInterface {
  HttpRideSpecApi({required ApiClient client}) : _client = client;

  final ApiClient _client;

  @override
  Future<HomeFeed> fetchHomeFeed() async {
    final json = await _client.getJson('home');
    return HomeFeed.fromJson(Map<String, dynamic>.from(json as Map));
  }

  @override
  Future<ConfiguratorBootstrap> fetchConfigurator() async {
    final json = await _client.getJson('configurator');
    return ConfiguratorBootstrap.fromJson(
      Map<String, dynamic>.from(json as Map),
    );
  }

  @override
  Future<List<GarageBuild>> fetchGarageBuilds() async {
    final json = await _client.getJson('garage');
    final list = (json as List).cast<dynamic>();
    return list
        .map(
          (item) =>
              GarageBuild.fromJson(Map<String, dynamic>.from(item as Map)),
        )
        .toList();
  }

  @override
  Future<List<OrderSummary>> fetchOrders() async {
    final json = await _client.getJson('orders');
    final list = (json as List).cast<dynamic>();
    return list
        .map(
          (item) =>
              OrderSummary.fromJson(Map<String, dynamic>.from(item as Map)),
        )
        .toList();
  }

  @override
  Future<ProfileSnapshot> fetchProfile() async {
    final json = await _client.getJson('profile');
    return ProfileSnapshot.fromJson(Map<String, dynamic>.from(json as Map));
  }
}
