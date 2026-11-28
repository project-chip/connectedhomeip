#
#    Copyright (c) 2025 Project CHIP Authors
#    All rights reserved.
#
#    Licensed under the Apache License, Version 2.0 (the "License");
#    you may not use this file except in compliance with the License.
#    You may obtain a copy of the License at
#
#        http://www.apache.org/licenses/LICENSE-2.0
#
#    Unless required by applicable law or agreed to in writing, software
#    distributed under the License is distributed on an "AS IS" BASIS,
#    WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
#    See the License for the specific language governing permissions and
#    limitations under the License.
#

import functools
from collections import defaultdict
from dataclasses import dataclass, field
from typing import Any, TypeAlias

import matter.clusters as Clusters
from matter.clusters.Types import Nullable
from matter.testing.problem_notices import ClusterPathLocation, ProblemNotice, ProblemSeverity


@dataclass
class TagProblem:
    root: int
    missing_attribute: bool
    missing_feature: bool
    duplicates: set[int]
    same_tag: set[int] = field(default_factory=set)

def parts_list_or_none(endpoint: int, endpoint_dict: dict[int, Any]):
    p = endpoint_dict[endpoint][Clusters.Descriptor].get(Clusters.Descriptor.Attributes.PartsList)
    if p is None:
        return None
    return set(p)

def create_topology_problem(endpoint: int, message: str):
    location = ClusterPathLocation(endpoint_id=endpoint, cluster_id=Clusters.Descriptor.id)
    return ProblemNotice(test_name="Tree graph", location=location, severity=ProblemSeverity.ERROR, problem=f"Bad topology on endpoint {endpoint}: {message}")

def separate_endpoint_types(endpoint_dict: dict[int, Any]) -> tuple[list[int], list[int]]:
    """Returns a tuple containing the list of flat endpoints and a list of tree endpoints"""
    flat = []
    tree = []

    for endpoint_id, endpoint in endpoint_dict.items():
        if endpoint_id == 0:
            continue
        AGGREGATOR_DEVICE_TYPE = 0x000e
        BRIDGED_NODE_DEVICE_TYPE = 0x0013
        device_types = [d.deviceType for d in endpoint[Clusters.Descriptor][Clusters.Descriptor.Attributes.DeviceTypeList]]
        if AGGREGATOR_DEVICE_TYPE in device_types or BRIDGED_NODE_DEVICE_TYPE in device_types:
            flat.append(endpoint_id)
        else:
            tree.append(endpoint_id)
    return (flat, tree)

def root_parts_list_valid(endpoint_dict: dict[int, Any]) -> list[ProblemNotice]:
    if parts_list_or_none(0, endpoint_dict) is None:
        return create_topology_problem(0, f"Endpoint doesn't have a partsList attribute")

    all_ids = set(endpoint_dict.keys()) - {0,}
    root_parts_list = parts_list_or_none(0, endpoint_dict)

    non_referenced_endpoints = all_ids - root_parts_list
    non_existent_endpoints = root_parts_list - all_ids

    problems: list[ProblemNotice] = []
    if non_referenced_endpoints:
        problems.append(create_topology_problem(0, f"Existing endpoints {non_referenced_endpoints} are not referenced in root partsList attribute"))

    if non_existent_endpoints:
        problems.append(create_topology_problem(0, f"Unknown endpoints {non_existent_endpoints} in root partsList attribute"))

    return problems

def parts_list_contain_itself(endpoint_dict: dict[int, Any]) -> list[ProblemNotice]:
    problems: list[ProblemNotice] = []
    for endpoint in endpoint_dict.keys():
        p = parts_list_or_none(endpoint, endpoint_dict)
        if p is None:
            problems.append(create_topology_problem(endpoint, "Missing partsList attribute"))

        elif endpoint in p:
            problems.append(create_topology_problem(endpoint, "PartsList attribute contains its own endpoint"))

    return problems

def get_all_descendants(endpoint_id: int, endpoint_dict: dict[int, Any]) -> set[int]:
    """Returns all the descendants of the given endpoint"""
    visited_endpoints: set[int] = set()
    children: set[int] = set()

    def add_children(endpoint_id: int, children: set[int]) -> None:
        if endpoint_id in visited_endpoints:
            return
        visited_endpoints.add(endpoint_id)
        immediate_children = parts_list_or_none(endpoint_id, endpoint_dict)
        if not immediate_children:
            return
        children.update(set(immediate_children))
        for child in immediate_children:
            add_children(child, children)

    add_children(endpoint_id, children)
    return children


def find_tree_roots(tree_endpoints: list[int], endpoint_dict: dict[int, Any]) -> set[int]:
    """Returns a set of all the endpoints in tree_endpoints that are roots for a tree (not include singletons)"""
    tree_roots = set()

    def find_tree_root(current_id: int) -> int:
        for endpoint_id, endpoint in endpoint_dict.items():
            if endpoint_id not in tree_endpoints:
                continue
            parts_list = endpoint[Clusters.Descriptor][Clusters.Descriptor.Attributes.PartsList]
            if current_id in parts_list:
                # this is not the root, move up
                return find_tree_root(endpoint_id)
        return current_id

    for endpoint_id in tree_endpoints:
        root = find_tree_root(endpoint_id)
        if root != endpoint_id:
            tree_roots.add(root)
    return tree_roots

def create_device_type_lists(roots: list[int], endpoint_dict: dict[int, Any]) -> dict[int, dict[int, set[int]]]:
    """Returns a list of endpoints per device type for each root in the list"""
    device_types: dict[int, dict[int, set[int]]] = {}
    for root in roots:
        tree_device_types: dict[int, set[int]] = defaultdict(set)
        eps = get_all_descendants(root, endpoint_dict)
        eps.add(root)
        for ep in eps:
            for d in endpoint_dict[ep][Clusters.Descriptor][Clusters.Descriptor.Attributes.DeviceTypeList]:
                tree_device_types[d.deviceType].add(ep)
        device_types[root] = dict(tree_device_types)  # Convert defaultdict to dict before storing

    return device_types


def get_direct_children_of_root(endpoint_dict: dict[int, Any]) -> set[int]:
    root_children = set(endpoint_dict[0][Clusters.Descriptor][Clusters.Descriptor.Attributes.PartsList])
    direct_children = root_children
    for ep in root_children:
        ep_children = set(endpoint_dict[ep][Clusters.Descriptor][Clusters.Descriptor.Attributes.PartsList])
        direct_children = direct_children - ep_children
    return direct_children


def create_device_type_list_for_root(direct_children: set[int], endpoint_dict: dict[int, Any]) -> dict[int, set[int]]:
    device_types = defaultdict(set)
    for ep in direct_children:
        for d in endpoint_dict[ep][Clusters.Descriptor][Clusters.Descriptor.Attributes.DeviceTypeList]:
            device_types[d.deviceType].add(ep)
    return device_types


def cmp_tag_list(a: Clusters.Globals.Structs.SemanticTagStruct, b: Clusters.Globals.Structs.SemanticTagStruct):
    if type(a.mfgCode) != type(b.mfgCode):
        return -1 if type(a.mfgCode) is Nullable else 1
    if a.mfgCode != b.mfgCode:
        # Adding type ignore for the comparison between potentially incompatible types
        return -1 if a.mfgCode < b.mfgCode else 1  # type: ignore
    if a.namespaceID != b.namespaceID:
        return -1 if a.namespaceID < b.namespaceID else 1
    if a.tag != b.tag:
        return -1 if a.tag < b.tag else 1
    if type(a.label) != type(b.label):
        return -1 if type(a.label) is Nullable or a.label is None else 1
    if a.label != b.label:
        # Adding type ignore for the comparison between potentially incompatible types
        return -1 if a.label < b.label else 1  # type: ignore
    return 0


def find_tag_list_problems(roots: list[int], device_types: dict[int, dict[int, set[int]]], endpoint_dict: dict[int, Any]) -> dict[int, TagProblem]:
    """Checks for non-spec compliant tag lists"""
    tag_problems = {}
    for root in roots:
        for _, endpoints in device_types[root].items():
            if len(endpoints) < 2:
                continue
            for endpoint in endpoints:
                missing_feature = not bool(endpoint_dict[endpoint][Clusters.Descriptor]
                                           [Clusters.Descriptor.Attributes.FeatureMap] & Clusters.Descriptor.Bitmaps.Feature.kTagList)
                if Clusters.Descriptor.Attributes.TagList not in endpoint_dict[endpoint][Clusters.Descriptor] or endpoint_dict[endpoint][Clusters.Descriptor][Clusters.Descriptor.Attributes.TagList] == []:
                    tag_problems[endpoint] = TagProblem(root=root, missing_attribute=True,
                                                        missing_feature=missing_feature, duplicates=endpoints)
                    continue
                # Check that this tag isn't the same as the other tags in the endpoint list
                duplicate_tags = set()
                for other in endpoints:
                    if other == endpoint:
                        continue
                    # The OTHER endpoint is missing a tag list attribute - ignore this here, we'll catch that when we assess this endpoint as the primary
                    if Clusters.Descriptor.Attributes.TagList not in endpoint_dict[other][Clusters.Descriptor]:
                        continue

                    if sorted(endpoint_dict[endpoint][Clusters.Descriptor][Clusters.Descriptor.Attributes.TagList], key=functools.cmp_to_key(cmp_tag_list)) == sorted(endpoint_dict[other][Clusters.Descriptor][Clusters.Descriptor.Attributes.TagList], key=functools.cmp_to_key(cmp_tag_list)):
                        duplicate_tags.add(other)
                if len(duplicate_tags) != 0:
                    duplicate_tags.add(endpoint)
                    tag_problems[endpoint] = TagProblem(root=root, missing_attribute=False, missing_feature=missing_feature,
                                                        duplicates=endpoints, same_tag=duplicate_tags)
                    continue
                if missing_feature:
                    tag_problems[endpoint] = TagProblem(root=root, missing_attribute=False,
                                                        missing_feature=missing_feature, duplicates=endpoints)

    return tag_problems


def flat_list_ok(flat_endpoint_id_to_check: int, endpoint_dict: dict[int, Any]) -> bool:
    '''Checks if the (flat) PartsList on the supplied endpoint contains all the sub-children of its parts.'''
    sub_children = set()
    for child in endpoint_dict[flat_endpoint_id_to_check][Clusters.Descriptor][Clusters.Descriptor.Attributes.PartsList]:
        sub_children.update(get_all_descendants(child, endpoint_dict))
    return all(item in endpoint_dict[flat_endpoint_id_to_check][Clusters.Descriptor][Clusters.Descriptor.Attributes.PartsList] for item in sub_children)


@dataclass
class EndpointTree:
    endpoint: int
    children: list[int]
    is_flat: bool = False
    is_tree_root: bool = False


TreeDict: TypeAlias = dict[int, EndpointTree]

def build_endpoint_tree(endpoint_dict: dict[int, Any]) -> tuple[TreeDict, list[ProblemNotice]]:
    problems: list[ProblemNotice] = []

    problems.extend(parts_list_contain_itself(endpoint_dict))
    problems.extend(root_parts_list_valid(endpoint_dict))

    flat_endpoints, tree_endpoints = separate_endpoint_types(endpoint_dict)
    flat_endpoints.append(0)

    # check that all flat endpoint pairs either have non intersecting partsLists, or one fully contains other.
    from itertools import combinations
    for e1, e2 in combinations(flat_endpoints, 2):
        p1 = parts_list_or_none(e1, endpoint_dict)
        p2 = parts_list_or_none(e2, endpoint_dict)
        if p1 is None or p2 is None:
            continue

        common = p1.intersection(p2)
        if common:
            if common == p1:
                # p2 contains p1, e1 is a descendant of e2, so we should find e1 in p2
                if e1 not in p2:
                    problems.append(create_topology_problem(e2, f"PartsList of this full-family endpoint probably should contain {e1}"))
            # same for p2
            elif common == p2:
                if e2 not in p1:
                    problems.append(create_topology_problem(e1, f"PartsList of this full-family endpoint probably should contain {e2}"))
            else:
                # partsLists intersect not fully, not good
                problems.append(create_topology_problem(e1, f"PartsList attributes of full-family endpoints {e1} and {e2} overlap but do not fully contain each other."))
                problems.append(create_topology_problem(e2, f"PartsList attributes of full-family endpoints {e2} and {e1} overlap but do not fully contain each other."))


    # trying to create the tree and get further problems can be an ambiguous process, so short circuit here
    if problems:
        return {}, problems

    all_endpoints: TreeDict = {}
    endpoint_parent: dict[int, int] = {}

    def build_endpoint_stack(start_endpoint: int, stop_endpoint: int | None = None) -> list[int]:
        """get ancestor lineage of an endpoint"""

        endpoint_stack = [start_endpoint]
        while endpoint_stack[0] != stop_endpoint and endpoint_stack[0] != -1:
            endpoint_stack.insert(0, endpoint_parent[endpoint_stack[0]])
        return endpoint_stack

    def build_endpoint(endpoint: int):
        direct_children: set[int] = set()

        if endpoint in tree_endpoints:
            direct_children = parts_list_or_none(endpoint, endpoint_dict)

        elif endpoint in flat_endpoints:
            all_descendants = parts_list_or_none(endpoint, endpoint_dict)
            indirect_descendants = set()
            for child in parts_list_or_none(endpoint, endpoint_dict):
                if parts_list_or_none(child, endpoint_dict) is not None:
                    indirect_descendants.update(parts_list_or_none(child, endpoint_dict))

            if not (indirect_descendants < all_descendants):
                problems.append(create_topology_problem(endpoint, f"PartsList doesn't contain endpoints {indirect_descendants - all_descendants}, which are descendants."))

            direct_children = all_descendants - indirect_descendants

        for child in direct_children:
            if endpoint_dict.get(child) is None:
                problems.append(create_topology_problem(endpoint, f"Partslist contains a non existent endpoint {child}"))
                continue

            if endpoint_parent.get(child) is not None:
                # endpoint cycle or multiple paths from root

                endpoint_stack = build_endpoint_stack(endpoint, child)

                # cycle
                if endpoint_stack[0] == child:
                    for problem_endpoint in endpoint_stack:
                        problems.append(create_topology_problem(problem_endpoint, f"Endpoint cycle {endpoint_stack}"))

                # repeated path from root to the `child` endpoint, need to get the last common ancestor of the paths
                if endpoint_stack[0] == -1:
                    other_path_stack = build_endpoint_stack(endpoint_parent[child])

                    latest_common_endpoint = -1
                    for first_path, second_path in zip(endpoint_stack, other_path_stack):
                        if first_path != second_path:
                            break
                        latest_common_endpoint = first_path

                    problems.append(create_topology_problem(latest_common_endpoint, f"Multiple paths from endpoint {latest_common_endpoint} to endpoint {child}"))
                continue

            endpoint_parent[child] = endpoint
            build_endpoint(child)
            if endpoint in flat_endpoints and child in tree_endpoints and parts_list_or_none(child, endpoint_dict):
                all_endpoints[child].is_tree_root = True

        all_endpoints[endpoint] = EndpointTree(endpoint=endpoint, children=list(direct_children), is_flat=(endpoint in flat_endpoints), is_tree_root=False)

    endpoint_parent[0] = -1
    build_endpoint(0)

    unused_endpoints = set(endpoint_dict.keys()) - set(endpoint_parent.keys())
    if unused_endpoints:
        problems.append(create_topology_problem(0, f"Endpoint tree created from root endpoint doesn't include endpoints {unused_endpoints}"))

    if problems:
        return {}, problems

    return all_endpoints, []

def parts_list_problems(endpoint_dict: dict[int, Any]) -> list[ProblemNotice]:
    """Returns problems like cycles, non existent endpoints, multiple paths from one endpoint to another, invalid flat parts lists"""
    _, problems = build_endpoint_tree(endpoint_dict)
    return problems
